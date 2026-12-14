// Последовательный декодер RAR переиспользует словарь между записями.
// Очередь владеет ограниченным числом буферов до окончания записи на диск.
package unpack

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"runtime"
	"sync"

	rar "github.com/nwaples/rardecode/v2"
)

const (
	rarIntermediateBuffer = 64 << 10
	rarSmallBuffer        = 16 << 10
	rarMediumBuffer       = 1 << 20
)

type rarWriteJob struct {
	file    entry
	data    []byte
	recycle chan<- []byte
}

func extractRARStream(ctx context.Context, path string, root *os.Root, workers int, progress func(int), compact bool) error {
	reader, err := OpenConversionRAR(path, compact)
	if err != nil {
		return ErrNative
	}
	defer func() { reader.Close() }()
	ctx, cancel := context.WithCancelCause(ctx)
	defer cancel(nil)
	// Один поток декодирует solid-блок, остальные создают файлы.
	writers := max(0, workers-1)
	var cache *rarDirectories
	// В Windows повторное открытие родительских каталогов особенно дорого.
	if runtime.GOOS == "windows" && writers > 0 {
		cache = &rarDirectories{}
		defer cache.close()
	}
	small := newRARBuffers(max(1, writers*2))
	// Пока писатели заняты созданием файлов, декодер заполняет вторую
	// группу слотов. Небольшие файлы занимают только фактический класс размера.
	medium := newRARBuffers(max(2, writers+1))
	// Не удерживаем по мегабайту на каждого писателя из-за редких больших записей.
	large := newRARBuffers(2)
	jobs := make(chan rarWriteJob, writers)
	var group sync.WaitGroup
	for range writers {
		group.Go(func() {
			dir := workerDirectory{shared: cache}
			defer dir.close()
			for job := range jobs {
				if ctx.Err() != nil {
					return
				}
				job.file.open = func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewReader(job.data)), nil }
				if err := dir.extract(root, job.file); err != nil {
					cancel(err)
					return
				}
				job.recycle <- job.data[:cap(job.data)]
			}
		})
	}
	serial := workerDirectory{shared: cache}
	defer serial.close()
	var directories []entry
	for ordinal := 0; ctx.Err() == nil; ordinal++ {
		header, nextErr := reader.Next()
		if nextErr == io.EOF {
			break
		}
		if nextErr != nil {
			if errors.Is(nextErr, rar.ErrArchiveEncrypted) || errors.Is(nextErr, rar.ErrArchivedFileEncrypted) {
				nextErr = ErrNative
			}
			cancel(nextErr)
			break
		}
		if rarNeedsNative(header) {
			cancel(ErrNative)
			break
		}
		e := entry{name: header.Name, mode: header.Mode(), size: uint64(header.UnPackedSize), modified: header.ModificationTime, progress: progress}
		if header.IsDir {
			name, err := localName(e.name)
			if err == nil {
				err = root.MkdirAll(name, 0755)
			}
			if err != nil {
				cancel(err)
				break
			}
			if !e.modified.IsZero() {
				e.name = name
				directories = append(directories, e)
			}
			continue
		}
		if e.size > rarMediumBuffer || writers == 0 {
			e.open = func() (io.ReadCloser, error) { return io.NopCloser(reader), nil }
			if err := serial.extract(root, e); err != nil {
				cancel(err)
				break
			}
			continue
		}
		pool, capacity := small, rarSmallBuffer
		if e.size > rarIntermediateBuffer {
			pool, capacity = large, rarMediumBuffer
		} else if e.size > rarSmallBuffer {
			pool, capacity = medium, rarIntermediateBuffer
		}
		err = queueRARFile(ctx, reader, e, pool, capacity, jobs)
		if compact && NeedsFullHistory(err) {
			// В очереди нет незавершённой записи. Восстанавливаем только
			// декодер, не трогая уже записанные файлы и счётчик прогресса.
			full, replayErr := replaySolid(ctx, path, ordinal, header)
			if replayErr != nil {
				cancel(replayErr)
				break
			}
			reader.Close()
			reader = full
			compact = false
			err = queueRARFile(ctx, reader, e, pool, capacity, jobs)
		}
		if err != nil {
			cancel(err)
			break
		}
	}
	close(jobs)
	group.Wait()
	if err := context.Cause(ctx); err != nil {
		return err
	}
	for i := len(directories) - 1; i >= 0; i-- {
		d := directories[i]
		if err := root.Chtimes(d.name, d.modified, d.modified); err != nil {
			return err
		}
	}
	return nil
}

func queueRARFile(ctx context.Context, reader io.WriterTo, e entry, pool chan []byte, capacity int, jobs chan<- rarWriteJob) error {
	var slot []byte
	select {
	case slot = <-pool:
	case <-ctx.Done():
		return context.Cause(ctx)
	}
	if uint64(cap(slot)) < e.size {
		// Записи 16–64 КиБ не требуют по 1 МиБ на каждый активный слот.
		size := min(64<<10, capacity)
		for size < int(e.size) {
			size *= 2
		}
		slot = make([]byte, size)
	}
	// WriteTo проверяет CRC даже при точном совпадении размера записи.
	buffer := rarBoundedBuffer(slot[:e.size])
	n, err := reader.WriteTo(&buffer)
	if err != nil {
		pool <- slot
		return err
	}
	if n != int64(e.size) {
		return io.ErrUnexpectedEOF
	}
	select {
	case jobs <- rarWriteJob{e, slot[:n], pool}:
		return nil
	case <-ctx.Done():
		return context.Cause(ctx)
	}
}

// Очередь передаёт ровно размер записи, а лишние байты обнаруживаются до записи на диск.
type rarBoundedBuffer []byte

func (b *rarBoundedBuffer) Write(p []byte) (int, error) {
	if len(p) > len(*b) {
		return 0, fmt.Errorf("данные длиннее записи RAR")
	}
	n := copy(*b, p)
	*b = (*b)[n:]
	return n, nil
}

func newRARBuffers(count int) chan []byte {
	pool := make(chan []byte, count)
	for range count {
		pool <- nil
	}
	return pool
}
