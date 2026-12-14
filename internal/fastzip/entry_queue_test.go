// Проверяет повторное использование ячеек очереди при перемешивании
// готовых записей и результатов работников, включая ошибку чтения.
package fastzip

import (
	"archive/zip"
	"errors"
	"strconv"
	"testing"
	"time"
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
		header, r := q.take()
		if header.Name != r.header.Name {
			t.Fatalf("заголовок %q, результат %q", header.Name, r.header.Name)
		}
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
		h := zip.FileHeader{Name: strconv.Itoa(i)}
		slot := q.reserve(int64(i), &h)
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

// TestOpenSample проверяет, что редкие задержки не расширяют очередь,
// а медленная серия после быстрой активирует её ровно один раз.
func TestOpenSample(t *testing.T) {
	var s openSample
	for i := 0; i < 128; i++ {
		if s.observe(0) || s.observe(time.Microsecond) || s.observe(10*time.Microsecond) {
			t.Fatal("расширение при быстрых открытиях")
		}
	}
	for i := 0; i < 128; i++ {
		elapsed := time.Microsecond
		if i < 63 {
			elapsed = time.Millisecond
		}
		if s.observe(elapsed) {
			t.Fatal("слишком мало медленных открытий")
		}
	}
	for i := 0; i < 128; i++ {
		if s.observe(time.Millisecond) != (i == 127) {
			t.Fatalf("неверный порог на записи %d", i)
		}
	}
	if s.observe(time.Second) {
		t.Fatal("повторное расширение")
	}
}

// TestStalledWindow проверяет границу второй ступени и сброс неполной серии.
func TestStalledWindow(t *testing.T) {
	for _, count := range []int{63, 64, 128} {
		var sample openSample
		for i := 0; i < 128; i++ {
			elapsed := time.Microsecond
			if i < 63 {
				elapsed = 3 * time.Millisecond
			}
			if sample.observe(elapsed) || sample.stalled() {
				t.Fatal("единичные задержки")
			}
		}
		for i := 0; i < 128; i++ {
			elapsed := time.Millisecond
			if i < count {
				elapsed = 2 * time.Millisecond
			}
			sample.observe(elapsed)
		}
		if !sample.done || sample.stalled() != (count >= 64) {
			t.Fatalf("задержки %d: %+v", count, sample)
		}
	}
}
