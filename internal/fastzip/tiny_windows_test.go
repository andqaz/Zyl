// Проверка открытия и чтения файлов при подготовке ZIP-записей Windows.
// Охватывает обе границы оптимизированных путей и освобождение дескрипторов.
package fastzip

import (
	"archive/zip"
	"bytes"
	"compress/flate"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// TestEntryFileWindows проверяет целостность распакованных данных и ошибки открытия.
func TestEntryFileWindows(t *testing.T) {
	root := t.TempDir()
	long := filepath.Join(root, strings.Repeat("z", 140), strings.Repeat("a", 140))
	if err := os.MkdirAll(long, 0700); err != nil {
		t.Fatal(err)
	}
	cache := &contentCache{scratch: make(chan *entryScratch, 1)}
	slots := make(chan struct{}, 1)
	for _, dir := range []string{root, long} {
		path := filepath.Join(dir, "данные-Қ.bin")
		for _, size := range []int{0, tinyEntryLimit - 1, tinyEntryLimit, scratchLimit - 1, scratchLimit} {
			want := bytes.Repeat([]byte{0x73}, size)
			if err := os.WriteFile(path, want, 0600); err != nil {
				t.Fatal(err)
			}
			info, err := os.Stat(path)
			if err != nil {
				t.Fatal(err)
			}
			h, err := sourceHeader(path, info)
			if err != nil {
				t.Fatal(err)
			}
			source := entry{path, *h}
			r := prepare(source, pools[5], nil, cache, 5, slots)
			if r.err != nil {
				t.Fatal(r.err)
			}
			data := r.data
			if r.header.Method == zip.Deflate {
				reader := flate.NewReader(bytes.NewReader(data))
				data, err = io.ReadAll(reader)
				closeErr := reader.Close()
				if err != nil || closeErr != nil {
					t.Fatalf("чтение %v, закрытие %v", err, closeErr)
				}
			}
			if !bytes.Equal(data, want) {
				t.Fatalf("размер %d: данные изменились", size)
			}
			if err := os.Remove(path); err != nil {
				t.Fatal(err)
			}
			missing := prepare(source, pools[5], nil, cache, 5, slots)
			if !errors.Is(missing.err, os.ErrNotExist) {
				t.Fatalf("ожидалась ошибка открытия: %v", missing.err)
			}
		}
	}
}
