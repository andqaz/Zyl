// Разбирает выход одного solid-блока строго по порядку каталога. Небольшие
// файлы записываются параллельно, крупные передаются без накопления в памяти.
package unpack

import (
	"bufio"
	"bytes"
	"context"
	"fmt"
	"io"
	"os"
	"sync"
)

func writeSolidStream(ctx context.Context, reader *bufio.Reader, root *os.Root, files []entry, writers int) error {
	ctx, cancel := context.WithCancelCause(ctx)
	defer cancel(nil)
	jobs := make(chan entry)
	var wg sync.WaitGroup
	for range writers {
		wg.Go(func() {
			var dir workerDirectory
			defer dir.close()
			for e := range jobs {
				if err := dir.extract(root, e); err != nil {
					cancel(fmt.Errorf("%s: %w", e.name, err))
					return
				}
			}
		})
	}
	var serial workerDirectory
	defer serial.close()
	for _, e := range files {
		if ctx.Err() != nil {
			break
		}
		if writers == 0 || e.size > 1<<20 {
			e.open = func() (io.ReadCloser, error) { return io.NopCloser(io.LimitReader(reader, int64(e.size))), nil }
			if err := serial.extract(root, e); err != nil {
				cancel(fmt.Errorf("%s: %w", e.name, err))
				break
			}
			continue
		}
		data := make([]byte, int(e.size))
		if _, err := io.ReadFull(reader, data); err != nil {
			cancel(fmt.Errorf("%s: %w", e.name, err))
			break
		}
		e.open = func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewReader(data)), nil }
		select {
		case jobs <- e:
		case <-ctx.Done():
		}
	}
	close(jobs)
	wg.Wait()
	return context.Cause(ctx)
}
