// Проверяет повторное использование Deflate в очереди ZIP и конкуренцию
// работников при разных входных данных с одинаковой контрольной суммой.
package fastzip

import (
	"bytes"
	"hash/crc32"
	"sync"
	"testing"
)

// TestSmallCacheCollision проверяет, что совпадение CRC не подменяет содержимое,
// даже если работники одновременно публикуют результаты в одну ячейку.
func TestSmallCacheCollision(t *testing.T) {
	if !nativeAvailable() {
		t.Skip("нужен нативный кодек Deflate")
	}
	a := append([]byte{0x21, 0x9d, 0x3a, 0x06, 0x29, 0xd1, 0x4a, 0x77}, make([]byte, 4096)...)
	b := append([]byte{0x9e, 0x07, 0xf6, 0x9f, 0x61, 0x01, 0x43, 0x2c}, make([]byte, 4096)...)
	crc := crc32.ChecksumIEEE(a)
	if crc != crc32.ChecksumIEEE(b) {
		t.Fatal("неверная пара CRC")
	}
	var cache smallCache
	scratch := new(entryScratch)
	first := cache.encode(a, 5, crc, scratch)
	second := cache.encode(a, 5, crc, scratch)
	third := cache.encode(a, 5, crc, scratch)
	if len(first) == 0 || !bytes.Equal(first, second) || !bytes.Equal(second, third) || &second[0] != &third[0] {
		t.Fatal("нет повторного использования блока")
	}
	var wg sync.WaitGroup
	for _, src := range [][]byte{a, b, a, b} {
		wg.Go(func() {
			buf := new(entryScratch)
			want := nativeEncode(src, 5, false)
			for range 64 {
				if got := cache.encode(src, 5, crc, buf); len(got) == 0 || !bytes.Equal(got, want) {
					t.Error("подмена блока при совпадении CRC")
					return
				}
			}
		})
	}
	wg.Wait()
	if !bytes.Equal(first, third) {
		t.Fatal("изменено содержимое очереди")
	}
}
