// Измеряет разбор, чтение, распаковку и проверку CRC ZIP без записи на диск.
// Контрольный архив передаётся через переменную окружения ZYL_TEST_ZIP.
package unpack

import (
	"io"
	"os"
	"runtime"
	"sync"
	"testing"
)

// BenchmarkZIPDecode проверяет одинаковый объём работы на каждом проходе.
func BenchmarkZIPDecode(b *testing.B) {
	path := os.Getenv("ZYL_TEST_ZIP")
	if path == "" {
		b.Skip("ZYL_TEST_ZIP")
	}
	b.ReportAllocs()
	for b.Loop() {
		c, err := openCatalog(path, ".zip", 0)
		if err != nil {
			b.Fatal(err)
		}
		groups := make(chan []entry)
		var wg sync.WaitGroup
		for range min(runtime.GOMAXPROCS(0), 8) {
			wg.Go(func() {
				for g := range groups {
					for _, e := range g {
						r, err := e.open()
						if err != nil {
							b.Error(err)
							continue
						}
						w := entryWriter{out: io.Discard, verify: e.checkCRC}
						n, err := copyEntry(&w, r, e.size)
						end := r.Close()
						if err != nil || end != nil || uint64(n) != e.size || e.checkCRC && w.crc != e.crc {
							b.Errorf("ошибка: %v %v %d", err, end, n)
						}
					}
				}
			})
		}
		for _, group := range c.groups {
			groups <- group
		}
		close(groups)
		wg.Wait()
		if err := c.closer.Close(); err != nil {
			b.Fatal(err)
		}
	}
}
