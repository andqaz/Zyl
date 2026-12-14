// Передаёт маленькие файлы из последовательного потока CAB или 7z дисковым работникам.
// Крупные пишутся напрямую; буферы очереди возвращаются после завершения записи.
package unpack

import (
	"bytes"
	"context"
	"fmt"
	"io"
	"os"
	"sync"
)

// solidJob передаёт работнику исключительное владение буфером до конца записи.
type solidJob struct {
	entry entry
	data  []byte
	pool  chan []byte
}

// Более крупные записи идут прямо в файл. Очередь коротких записей скрывает
// задержку создания файлов и не удерживает мегабайтный буфер на каждый элемент.
const solidQueuedLimit = 256 << 10

// writeSolidFiles читает файлы строго по порядку. Для системного CAB next
// переходит к следующему заголовку. При ошибке ждём всех запущенных работников.
func writeSolidFiles(parent context.Context, root *os.Root, files []entry, workers int, reader io.Reader, next func(entry) error) error {
	ctx, cancel := context.WithCancelCause(parent)
	defer cancel(nil)
	small := make(chan []byte, workers+1)
	for range cap(small) {
		small <- nil
	}
	medium := make(chan []byte, 2)
	for range cap(medium) {
		medium <- nil
	}
	jobs := make(chan solidJob, workers)
	var group sync.WaitGroup
	for range workers {
		group.Go(func() {
			var dir workerDirectory
			defer dir.close()
			for job := range jobs {
				if ctx.Err() != nil {
					return
				}
				job.entry.open = func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewReader(job.data)), nil }
				if err := dir.extract(root, job.entry); err != nil {
					cancel(fmt.Errorf("%s: %w", job.entry.name, err))
					return
				}
				job.pool <- job.data[:cap(job.data)]
			}
		})
	}
	var serial workerDirectory
	defer serial.close()
	for _, e := range files {
		if ctx.Err() != nil {
			break
		}
		if next != nil {
			if err := next(e); err != nil {
				cancel(err)
				break
			}
		}
		if workers == 0 || e.size > solidQueuedLimit {
			e.open = func() (io.ReadCloser, error) { return io.NopCloser(io.LimitReader(reader, int64(e.size))), nil }
			if err := serial.extract(root, e); err != nil {
				cancel(fmt.Errorf("%s: %w", e.name, err))
				break
			}
			continue
		}
		pool, capacity := small, 16<<10
		if e.size > uint64(capacity) {
			pool, capacity = medium, solidQueuedLimit
		}
		var slot []byte
		select {
		case slot = <-pool:
		case <-ctx.Done():
			continue
		}
		if slot == nil {
			slot = make([]byte, capacity)
		}
		data := slot[:e.size]
		if _, err := io.ReadFull(reader, data); err != nil {
			cancel(fmt.Errorf("%s: %w", e.name, err))
			break
		}
		select {
		case jobs <- solidJob{e, data, pool}:
		case <-ctx.Done():
		}
	}
	close(jobs)
	group.Wait()
	return context.Cause(ctx)
}
