// Общий счётчик записанных байтов для компактного окна распаковки.
package unpack

import (
	"sync"
	"time"
)

type byteCounter func(int)

func (c byteCounter) Write(p []byte) (int, error) { c(len(p)); return len(p), nil }

func attachProgress(c *catalog, notify func(int)) {
	var total, done uint64
	for _, group := range c.groups {
		for _, e := range group {
			total += e.size
		}
	}
	if total == 0 {
		return
	}
	var mu sync.Mutex
	var last time.Time
	prev := -1
	count := func(n int) {
		mu.Lock()
		defer mu.Unlock()
		done += uint64(n)
		v := int(float64(done) * 100 / float64(total))
		if v != prev && (v == 100 || time.Since(last) >= 100*time.Millisecond) {
			last = time.Now()
			prev = v
			notify(v)
		}
	}
	for _, group := range c.groups {
		for i := range group {
			group[i].progress = count
		}
	}
}
