// Проверяет переключение родительского каталога писателя и границу потоковой записи.
// Одинаковые имена в соседних папках помогают обнаружить запись через устаревший дескриптор.
package tarstream

import (
	"archive/tar"
	"bytes"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestWriterChangesParentAcrossSizeBoundary(t *testing.T) {
	stamp := time.Unix(1700000000, 0)
	entries := []struct {
		name string
		size int
	}{
		{"one/item", extractMediumSize},
		{"two/item", extractMediumSize},
		{"two/stream", extractMediumSize + 1},
		{"one/stream", extractMediumSize + 1},
		{"one/small", extractSmallSize},
		{"two/small", extractSmallSize + 1},
		{"item", 0},
	}
	var archive bytes.Buffer
	w := tar.NewWriter(&archive)
	for i, entry := range entries {
		h := &tar.Header{Name: entry.name, Mode: 0644, Size: int64(entry.size), ModTime: stamp}
		if err := w.WriteHeader(h); err != nil {
			t.Fatal(err)
		}
		if _, err := w.Write(bytes.Repeat([]byte{byte(i + 1)}, entry.size)); err != nil {
			t.Fatal(err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	if err := Extract(&archive, dir, ".tar", 1); err != nil {
		t.Fatal(err)
	}
	for i, entry := range entries {
		path := filepath.Join(dir, entry.name)
		data, err := os.ReadFile(path)
		if err != nil || !bytes.Equal(data, bytes.Repeat([]byte{byte(i + 1)}, entry.size)) {
			t.Fatalf("%s: содержимое не совпало: %v", entry.name, err)
		}
		info, err := os.Stat(path)
		if err != nil || !info.ModTime().Equal(stamp) {
			t.Fatalf("%s: время изменения не сохранилось: %v", entry.name, err)
		}
	}
}
