// Подсчитывает объём исходных файлов ZIP и передаёт прогресс при фактическом чтении байтов.
package fastzip

import (
	"io"
	"io/fs"
	"path/filepath"
	"sync"
	"time"
)

type packCounter struct {
	total, done int64
	last        time.Time
	sync.Mutex
	report func(int)
}

func countSources(root string, report func(int)) (*packCounter, error) {
	if report == nil {
		return nil, nil
	}
	counter := &packCounter{report: report}
	err := filepath.WalkDir(root, func(_ string, entry fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if !entry.Type().IsRegular() {
			return nil
		}
		info, err := entry.Info()
		if err == nil {
			counter.total += info.Size()
		}
		return err
	})
	return counter, err
}

func (c *packCounter) reader(r io.Reader) io.Reader {
	if c == nil {
		return r
	}
	return io.TeeReader(r, c)
}

func (c *packCounter) Write(p []byte) (int, error) {
	c.Lock()
	defer c.Unlock()
	c.done += int64(len(p))
	if c.total > 0 && (time.Since(c.last) >= 150*time.Millisecond || c.done == c.total) {
		c.report(min(99, int(100*float64(c.done)/float64(c.total))))
		c.last = time.Now()
	}
	return len(p), nil
}
