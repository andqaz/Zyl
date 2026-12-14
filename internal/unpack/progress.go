// Общий счётчик записанных байтов для компактного окна распаковки.
package unpack

import (
	"sync"
	"time"
)

func (c *catalog) unpackedBytes() uint64 {
	var total uint64
	for _, group := range c.groups {
		for i := range group {
			if group[i].size > ^uint64(0)-total {
				return ^uint64(0)
			}
			total += group[i].size
		}
	}
	return total
}

func attachProgress(c *catalog, total uint64, notify func(int)) {
	count := makeProgress(total, notify)
	for _, group := range c.groups {
		for i := range group {
			group[i].progress = count
		}
	}
}

func makeProgress(total uint64, notify func(int)) func(int) {
	var done uint64
	if total == 0 {
		return nil
	}
	// Одновременно защищает счётчик и решение об отправке уведомления.
	var mu sync.Mutex
	// Отметка последней отправки ограничивает частоту сообщений.
	var last time.Time
	// Отрицательное начальное значение позволяет сообщить первые ноль процентов.
	prev := -1
	// Один обработчик на все записи объединяет прогресс параллельных декодеров.
	return func(n int) {
		mu.Lock()
		defer mu.Unlock()
		done += uint64(n)
		// Последний процент относится к проверке данных и восстановлению метаданных.
		v := min(99, int(float64(done)*100/float64(total)))
		if v != prev && time.Since(last) >= 100*time.Millisecond {
			last = time.Now()
			prev = v
			notify(v)
		}
	}
}
