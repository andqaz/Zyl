// Подсчитывает объём исходных файлов ZIP и передаёт прогресс при фактическом чтении байтов.
package fastzip

import (
	"io"
	"sync"
	"time"
	"zyl/internal/sourcebytes"
)

type packCounter struct {
	// Объём входа и обработанная часть измеряются в байтах до сжатия.
	total, done int64
	// Время последнего отчёта ограничивает частоту обновления интерфейса.
	last time.Time
	sync.Mutex
	// Подписчик получает процент выполнения всего обхода.
	report func(int)
}

func countSources(root string, report func(int)) (*packCounter, error) {
	if report == nil {
		return nil, nil
	}
	total, err := sourcebytes.Count(root)
	if err != nil {
		return nil, err
	}
	return &packCounter{total: total, report: report}, nil
}

func (c *packCounter) reader(r io.Reader) io.Reader {
	if c == nil {
		return r
	}
	return io.TeeReader(r, c)
}

func (c *packCounter) Write(p []byte) (int, error) {
	c.advance(int64(len(p)))
	return len(p), nil
}

func (c *packCounter) advance(size int64) {
	if c == nil || size == 0 {
		return
	}
	c.Lock()
	defer c.Unlock()
	c.done += size
	if c.total > 0 && (time.Since(c.last) >= 150*time.Millisecond || c.done == c.total) {
		c.report(min(99, int(100*float64(c.done)/float64(c.total))))
		c.last = time.Now()
	}
}
