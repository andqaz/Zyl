// Проверяет владение данными ZIP между повторными вызовами нативного
// Deflate. Результат остаётся в очереди, пока работник читает новый файл.
package fastzip

import (
	"bytes"
	"compress/flate"
	"io"
	"os"
	"path/filepath"
	"testing"
)

// TestEntryScratchReuse проверяет границы буфера и повторное чтение после ошибки размера.
func TestEntryScratchReuse(t *testing.T) {
	if !nativeAvailable() {
		t.Skip("нужен нативный кодек Deflate")
	}
	cache := &contentCache{scratch: make(chan *entryScratch, 1)}
	slots := make(chan struct{}, 1)
	path := filepath.Join(t.TempDir(), "data")
	pack := func(data []byte, delta int) result {
		t.Helper()
		if err := os.WriteFile(path, data, 0600); err != nil {
			t.Fatal(err)
		}
		info, err := os.Stat(path)
		if err != nil {
			t.Fatal(err)
		}
		header, err := sourceHeader(path, info)
		if err != nil {
			t.Fatal(err)
		}
		header.UncompressedSize64 = uint64(len(data) + delta)
		return prepare(entry{path, *header}, pools[5], nil, cache, 5, slots)
	}
	for _, n := range []int{tinyEntryLimit, scratchLimit - 1, scratchLimit} {
		want := bytes.Repeat([]byte{0xA5}, n)
		first := pack(want, 0)
		if first.err != nil {
			t.Fatal(first.err)
		}
		if r := pack(want, -1); r.err == nil {
			t.Fatal("изменение размера не замечено")
		}
		if r := pack(bytes.Repeat([]byte{0x5A}, scratchLimit-1), 0); r.err != nil {
			t.Fatal(r.err)
		}
		if len(cache.scratch) != 1 {
			t.Fatal("буфер не возвращён")
		}
		reader := flate.NewReader(bytes.NewReader(first.data))
		got, err := io.ReadAll(reader)
		closeErr := reader.Close()
		if err != nil || closeErr != nil || !bytes.Equal(got, want) {
			t.Fatalf("размер %d, чтение %v, закрытие %v", n, err, closeErr)
		}
	}
}
