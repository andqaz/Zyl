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

// У большого каталога мелких файлов создание файлов занимает больше
// времени, чем декодирование последовательного потока.
func smallSolid(count int, size uint64) bool {
	const minFiles = 1024
	const maxMean = 32 << 10
	return count >= minFiles && size/uint64(count) <= maxMean
}

type batch struct {
	// Группа записей для одного запуска нативного декодера.
	files []entry
	// Несжатый объём группы используется как оценка нагрузки.
	size uint64
}

// nativeStreams сохраняет каждый solid-блок у одного работника и проверяет CRC каждой записи на выходе.
func nativeStreams(ctx context.Context, cancel context.CancelCauseFunc, archive string, root *os.Root, groups [][]entry, workers int, hasLinks bool) (bool, error) {
	if !strings.EqualFold(filepath.Ext(archive), ".7z") || len(groups) == 0 {
		return false, nil
	}
	// Для небольшого архива запуск восьми копий декодера дороже разбора
	// самих данных. Оставляем небольшие очереди Go, крупные делим по блокам.
	var total uint64
	count := 0
	for _, group := range groups {
		count += len(group)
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
			total += e.size
		}
	}
	jobs := min(workers, len(groups))
	if total < nativeMinimumSize {
		if total < 1<<20 || count < 64 {
			return false, nil
		}
		// Один декодер последовательно читает небольшие потоки; запись идёт параллельно.
		jobs = 1
	}
	engine, err := sevenzip.Decoder()
	if err != nil {
		return false, nil
	}
	// Один solid-блок уже упорядочен по каталогу. Не копируем все записи
	// во второй срез и не запускаем отдельную очередь декодеров.
	if len(groups) == 1 {
		return true, decodeBatch(ctx, engine, archive, root, groups[0], workers, !hasLinks, smallSolid(count, total))
	}
	bins := make([]batch, jobs)
	for _, group := range groups {
		best := 0
		for i := 1; i < len(bins); i++ {
			if bins[i].size < bins[best].size {
				best = i
			}
		}
		bins[best].files = append(bins[best].files, group...)
		for _, e := range group {
			bins[best].size += e.size
		}
	}
	// Открытые ресурсы можно освобождать только после выхода всех работников.
	var wg sync.WaitGroup
	for _, b := range bins {
		if len(b.files) == 0 {
			continue
		}
		sort.Slice(b.files, func(i, j int) bool { return b.files[i].order < b.files[j].order })
		wg.Go(func() {
			// Отказ декодера отменяет соседние группы той же операции.
			if err := decodeBatch(ctx, engine, archive, root, b.files, workers/len(bins), len(bins) == 1 && !hasLinks, smallSolid(len(b.files), b.size)); err != nil {
				cancel(err)
			}
		})
	}
	wg.Wait()
	return true, context.Cause(ctx)
}

func decodeBatch(ctx context.Context, engine, archive string, root *os.Root, files []entry, threads int, allEntries, smallFiles bool) error {
	if !allEntries && len(files) == 1 && files[0].size >= nativeMinimumSize {
		return decodeSingleFile(ctx, engine, archive, root, files[0], threads)
	}
	// Дочерний декодер привязан к контексту отмены.
	writers := 0
	if smallFiles {
		// Один декодер не требует дополнительных буферов LZMA2.
		writers = threads - 1
	} else if len(files) >= 64 {
		writers = min(3, threads-1)
	}
	args := []string{"x", "-so", "-bso0", "-bsp0", "-spd", "-ssc", "-scsUTF-8", "-mmt=" + strconv.Itoa(threads-writers)}
	if !allEntries {
		list, err := batchList(filepath.Dir(root.Name()), files)
		if err != nil {
			return err
		}
		defer os.Remove(list)
		args = append(args, "-i@"+list)
	}
	cmd := exec.CommandContext(ctx, engine, append(args, "--", archive)...)

	cmd.Stderr = os.Stderr
	// Стандартный вывод декодера содержит байты файлов в порядке списка.
	stream, writeEnd, err := decoderPipe()
	if err != nil {
		return err
	}
	defer stream.Close()
	cmd.Stdout = writeEnd
	err = cmd.Start()
	writeEnd.Close() // EOF наступает после закрытия последней копии в дочернем процессе.
	if err != nil {
		return err
	}
	// Буфер чтения сглаживает разницу между размером системного канала и записями архива.
	reader := bufio.NewReaderSize(stream, 128<<10)
	err = writeSolidFiles(ctx, root, files, writers, reader, nil)
	if err == nil {
		// После последней записи ожидается конец потока без лишних данных.
		if _, e := reader.ReadByte(); e != io.EOF {
			err = fmt.Errorf("неожиданный конец потока декодера: %v", e)
		}
	}
	if err != nil {
		stream.Close()
	}
	// Сохраняем результат этой стадии отдельно, чтобы не потерять причину неполного чтения.
	waitErr := cmd.Wait()
	if err != nil {
		return err
	}
	return waitErr
}

// Списки требуются только для выборки отдельных блоков. При чтении всего
// архива декодер сам перечисляет записи в порядке контейнера.
func batchList(parent string, files []entry) (string, error) {
	list, err := os.CreateTemp(parent, ".zyl-names-")
	if err != nil {
		return "", err
	}
	w := bufio.NewWriter(list)
	for _, e := range files {
		if _, err = fmt.Fprintln(w, e.name); err != nil {
			break
		}
	}
	if err == nil {
		err = w.Flush()
	}
	if closeErr := list.Close(); err == nil {
		err = closeErr
	}
	if err != nil {
		os.Remove(list.Name())
		return "", err
	}
	return list.Name(), nil
}
