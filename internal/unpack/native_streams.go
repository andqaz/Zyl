// Параллельное чтение крупных 7z через нативные декодеры. Данные поступают по каналам ОС прямо в целевые файлы.
package unpack

import (
	"bufio"
	"context"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"

	"zyl/internal/sevenzip"
)

const nativeMinimumSize = 8 << 20

type batch struct {
	files []entry
	size  uint64
}

// nativeStreams сохраняет каждый solid-блок у одного работника и проверяет CRC каждой записи на выходе.
func nativeStreams(ctx context.Context, cancel context.CancelCauseFunc, archive string, root *os.Root, groups [][]entry, workers int) (bool, error) {
	if !strings.EqualFold(filepath.Ext(archive), ".7z") || len(groups) == 0 {
		return false, nil
	}
	bins := make([]batch, min(workers, len(groups)))
	var total uint64
	for _, group := range groups {
		best := 0
		for i := 1; i < len(bins); i++ {
			if bins[i].size < bins[best].size {
				best = i
			}
		}
		for _, e := range group {
			if e.name != strings.TrimSpace(e.name) || strings.ContainsAny(e.name, "\r\n*?") || strings.HasPrefix(e.name, "@") {
				return false, nil
			}
			if _, err := localName(e.name); err != nil {
				return true, err
			}
			if !e.mode.IsRegular() || int64(e.size) < 0 {
				return true, fmt.Errorf("неподдерживаемая запись: %q", e.name)
			}
			bins[best].files = append(bins[best].files, e)
			bins[best].size += e.size
			total += e.size
		}
	}
	if total < nativeMinimumSize {
		return false, nil
	}
	engine, err := sevenzip.Decoder()
	if err != nil {
		return false, nil
	}
	var wg sync.WaitGroup
	for _, b := range bins {
		if len(b.files) == 0 {
			continue
		}
		sort.Slice(b.files, func(i, j int) bool { return b.files[i].order < b.files[j].order })
		wg.Go(func() {
			if err := decodeBatch(ctx, engine, archive, root, b.files, workers/len(bins)); err != nil {
				cancel(err)
			}
		})
	}
	wg.Wait()
	return true, context.Cause(ctx)
}

func decodeBatch(ctx context.Context, engine, archive string, root *os.Root, files []entry, threads int) error {
	// В списке только имена. Он лежит вне дерева результата и удаляется после выхода дочернего процесса.
	list, err := os.CreateTemp(filepath.Dir(root.Name()), ".zyl-names-")
	if err != nil {
		return err
	}
	defer os.Remove(list.Name())
	writer := bufio.NewWriter(list)
	for _, e := range files {
		if _, err := fmt.Fprintln(writer, e.name); err != nil {
			list.Close()
			return err
		}
	}
	flushErr := writer.Flush()
	closeErr := list.Close()
	if flushErr != nil {
		return flushErr
	}
	if closeErr != nil {
		return closeErr
	}
	cmd := exec.CommandContext(ctx, engine, "x", "-so", "-bso0", "-bsp0", "-spd", "-ssc", "-scsUTF-8", "-mmt="+strconv.Itoa(threads), "-i@"+list.Name(), "--", archive)
	cmd.Stderr = os.Stderr
	stream, err := cmd.StdoutPipe()
	if err != nil {
		return err
	}
	if err := cmd.Start(); err != nil {
		return err
	}
	reader := bufio.NewReaderSize(stream, 128<<10)
	for _, e := range files {
		e.open = func() (io.ReadCloser, error) { return io.NopCloser(io.LimitReader(reader, int64(e.size))), nil }
		if err = extractFile(root, e); err != nil {
			err = fmt.Errorf("%s: %w", e.name, err)
			break
		}
	}
	if err == nil {
		if _, e := reader.ReadByte(); e != io.EOF {
			err = fmt.Errorf("неожиданный конец потока декодера: %v", e)
		}
	}
	if err != nil {
		stream.Close()
	}
	waitErr := cmd.Wait()
	if err != nil {
		return err
	}
	return waitErr
}
