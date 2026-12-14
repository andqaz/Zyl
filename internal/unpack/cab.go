// Связывает последовательные потоки CAB с существующей очередью безопасной
// записи Zyl. Независимые папки делят бюджет работников одной операции.
package unpack

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"sync"
	"zyl/internal/cab"
	"zyl/internal/sevenzip"
)

var nativeCabinet func(context.Context, string, *os.Root, []entry, int) (bool, error)

func extractCab(path, dir string, workers int, notify func(int)) error {
	a, err := cab.Open(path)
	if errors.Is(err, cab.ErrUnsupported) {
		return ErrNative
	}
	if err != nil {
		return err
	}
	defer a.Close()
	groups := make([][]entry, len(a.Groups))
	offsets := make([]uint64, len(groups))
	var total uint64
	native := false
	for _, g := range a.Groups {
		// Системный libarchive читает LZX, а Quantum передаём полному декодеру.
		if method := g.Method & 15; method != 0 && method != 1 && method != 3 {
			return ErrNative
		}
		if g.Method != 0 && g.Method != 1 {
			native = true
		}
	}
	var ordered []entry
	if native {
		ordered = make([]entry, 0, len(a.Files))
	} else if len(groups) == 1 {
		groups[0] = make([]entry, 0, len(a.Files))
	}
	for _, f := range a.Files {
		if _, err := localName(f.Name); err != nil {
			return err
		}
		if offsets[f.Group] != uint64(f.Offset) {
			return ErrNative
		}
		offsets[f.Group] += uint64(f.Size)
		total += uint64(f.Size)
		e := entry{name: f.Name, size: uint64(f.Size), mode: 0600, modified: f.Modified}
		if f.ReadOnly {
			e.mode = 0400
		}
		if native {
			ordered = append(ordered, e)
		} else {
			groups[f.Group] = append(groups[f.Group], e)
		}
	}
	if notify != nil {
		count := makeProgress(total, notify)
		for i := range ordered {
			ordered[i].progress = count
		}
		for _, group := range groups {
			for i := range group {
				group[i].progress = count
			}
		}
	}
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	ctx, cancel := context.WithCancelCause(context.Background())
	defer cancel(nil)
	if native {
		if nativeCabinet != nil {
			handled, err := nativeCabinet(ctx, path, root, ordered, workers)
			if handled {
				if err == nil && notify != nil {
					notify(100)
				}
				return err
			}
		}
		// В полном движке порядок вывода определяется папками CAB.
		// Неоднозначный каталог передаём штатной распаковке по именам.
		last := 0
		for _, f := range a.Files {
			if f.Group < last {
				return ErrNative
			}
			last = f.Group
		}
		engine, err := sevenzip.FullEngine()
		if err != nil {
			return err
		}
		err = decodeBatch(ctx, engine, path, root, ordered, workers, true, false)
		if err == nil && notify != nil {
			notify(100)
		}
		return err
	}
	jobs := make(chan int)
	var wg sync.WaitGroup
	threads := min(workers, len(groups))
	writers := 0
	if threads == 1 {
		writers = min(3, workers-1)
	}
	for range threads {
		wg.Go(func() {
			for i := range jobs {
				r, err := a.Stream(i)
				if err == nil {
					buf := bufio.NewReaderSize(r, blockSizeCAB)
					err = writeSolidFiles(ctx, root, groups[i], writers, buf, nil)
					if err == nil {
						if _, e := buf.ReadByte(); e != io.EOF {
							err = fmt.Errorf("лишние или повреждённые данные CAB: %v", e)
						}
					}
					r.Close()
				}
				if err != nil {
					cancel(err)
					return
				}
			}
		})
	}
send:
	for i := range groups {
		select {
		case jobs <- i:
		case <-ctx.Done():
			break send
		}
	}
	close(jobs)
	wg.Wait()
	if err := context.Cause(ctx); err != nil {
		return err
	}
	if notify != nil {
		notify(100)
	}
	return nil
}

const blockSizeCAB = 32 << 10
