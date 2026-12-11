// Проверяет повторное использование ячеек очереди при перемешивании
// готовых записей и результатов работников, включая ошибку чтения.
package fastzip

import (
	"archive/zip"
	"errors"
	"strconv"
	"testing"
)

func TestEntryQueueWraparound(t *testing.T) {
	const limit = 3
	q := newEntryQueue(limit)
	defer close(q.jobs)
	failed := errors.New("read failed")
	work := func(e entry) result {
		r := result{header: e.header}
		if e.header.Name == "17" {
			r.err = failed
		}
		return r
	}
	next := 0
	check := func() {
		t.Helper()
		r := q.take()
		if r.header.Name != strconv.Itoa(next) || (next == 17) != (r.err == failed) {
			t.Fatalf("entry %d: %s, %v", next, r.header.Name, r.err)
		}
		next++
	}
	entries := 2*len(q.ring) + 1
	for i := 0; i < entries; i++ {
		if q.count == len(q.ring) {
			check()
		}
		slot := q.reserve(int64(i))
		h := zip.FileHeader{Name: strconv.Itoa(i)}
		if i%3 == 0 {
			slot.ready = &result{header: h}
		} else {
			q.submit(slot, entry{header: h}, limit, work)
		}
	}
	for q.count > 0 {
		check()
	}
	if q.bytes != 0 || next != entries {
		t.Fatalf("pending bytes=%d, received=%d", q.bytes, next)
	}
}
