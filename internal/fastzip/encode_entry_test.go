// Проверяет границы независимых сегментов одной записи ZIP. Эталоном служит
// обычный декодер Go, включая случай, когда для сжатия разрешён один работник.
package fastzip

import (
	"bytes"
	"compress/flate"
	"io"
	"testing"
)

func TestEncodeEntrySegments(t *testing.T) {
	if !nativeAvailable() {
		t.Skip("Требуется нативный Deflate рядом с исполняемым файлом теста")
	}
	const boundary = 4 << 20
	data := make([]byte, 6<<20)
	for i := range data {
		data[i] = byte((i >> 7) ^ i ^ (i >> 19))
	}
	for _, size := range []int{boundary - 1, boundary, boundary + 1, boundary + (64 << 10) - 1, boundary + (64 << 10), len(data)} {
		var reference []byte
		for _, limit := range []int{1, 8} {
			slots := make(chan struct{}, limit)
			slots <- struct{}{}
			got := encodeEntry(&contentCache{}, data[:size], 1, slots)
			if reference != nil && !bytes.Equal(got, reference) {
				t.Fatalf("разные потоки Deflate при размере %d", size)
			}
			reference = got
			decoder := flate.NewReader(bytes.NewReader(got))
			restored, err := io.ReadAll(decoder)
			decoder.Close()
			if err != nil || !bytes.Equal(restored, data[:size]) {
				t.Fatalf("размер %d, работников %d: %v", size, limit, err)
			}
		}
	}
}
