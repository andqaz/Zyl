// Очередь подготовки ZIP-записей. Ограниченный набор работников читает
// файлы параллельно; писатель забирает результаты в исходном порядке.
package fastzip

import (
	"archive/zip"
	"time"
)

// openSample принадлежит писателю. Единичная задержка при запуске не
// должна увеличивать число одновременных обращений к файловой системе.
type openSample struct {
	count, slow, stalls int
	done                bool
}

func (s *openSample) observe(elapsed time.Duration) bool {
	const window = 128
	const stall = 2 * time.Millisecond
	const slowOpen = 500 * time.Microsecond
	if elapsed <= 0 || s.done {
		return false
	}
	s.count++
	if elapsed >= stall {
		s.stalls++
	}
	if elapsed >= slowOpen {
		s.slow++
	}
	if s.count == window {
		s.done = s.slow >= window/2
		if !s.done {
			*s = openSample{}
		}
	}
	return s.done
}

func (s *openSample) stalled() bool { return s.done && s.stalls >= s.count/2 }

type preparedSlot struct {
	header *zip.FileHeader
	done   chan result
	ready  *result
	size   int64
}
type prepareJob struct {
	entry entry
	done  chan result
}
type entryQueue struct {
	ring        []preparedSlot
	head, count int
	bytes       int64
	jobs        chan prepareJob
	workers     int
}

func newEntryQueue(limit int) *entryQueue {
	// Длинная запись в начале очереди не должна оставлять остальных работников
	// без задач. Объём ожидающих данных отдельно ограничен в appendTree.
	const depthPerWorker = 64
	capacity := limit * depthPerWorker
	return &entryQueue{ring: make([]preparedSlot, capacity), jobs: make(chan prepareJob, capacity)}
}

func (q *entryQueue) reserve(size int64, header *zip.FileHeader) *preparedSlot {
	slot := &q.ring[(q.head+q.count)%len(q.ring)]
	q.count++
	q.bytes += size
	slot.size = size
	slot.header = header
	return slot
}

func (q *entryQueue) submit(slot *preparedSlot, e entry, limit int, work func(entry) result) {
	if slot.done == nil {
		slot.done = make(chan result, 1)
	}
	if q.workers < min(limit, q.count) {
		q.workers++
		go func() {
			for j := range q.jobs {
				j.done <- work(j.entry)
			}
		}()
	}
	q.jobs <- prepareJob{e, slot.done}
}

func (q *entryQueue) take() (*zip.FileHeader, result) {
	slot := &q.ring[q.head]
	header := slot.header
	slot.header = nil
	q.head = (q.head + 1) % len(q.ring)
	q.count--
	q.bytes -= slot.size
	if slot.ready != nil {
		r := *slot.ready
		slot.ready = nil
		return header, r
	}
	return header, <-slot.done
}
