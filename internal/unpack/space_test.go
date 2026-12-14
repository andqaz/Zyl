// Проверяет предварительную оценку объёма распаковки по каталогу ZIP.
// Тест использует реальную файловую систему без заполнения диска.
package unpack

import (
	"archive/zip"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// TestSpacePreflight проверяет отказ до создания первого файла.
func TestSpacePreflight(t *testing.T) {
	dir := t.TempDir()
	free, err := freeSpace(dir)
	if err != nil {
		t.Fatal(err)
	}
	path := filepath.Join(t.TempDir(), "large.zip")
	f, err := os.Create(path)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	w := zip.NewWriter(f)
	if _, err := w.CreateRaw(&zip.FileHeader{Name: "large", UncompressedSize64: free + 1<<40}); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if err := Extract(path, dir, 1); err == nil || !strings.Contains(err.Error(), "недостаточно места") {
		t.Fatalf("ожидался отказ из-за нехватки места, получено %v", err)
	}
	if files, err := os.ReadDir(dir); err != nil || len(files) != 0 {
		t.Fatalf("содержимое каталога после отказа %v, ошибка %v", files, err)
	}
}

// TestUnpackedBytesOverflow исключает обход проверки при переполнении суммы.
func TestUnpackedBytesOverflow(t *testing.T) {
	c := catalog{groups: [][]entry{{{size: ^uint64(0)}}, {{size: 1}}}}
	if got := c.unpackedBytes(); got != ^uint64(0) {
		t.Fatalf("сумма после переполнения %d", got)
	}
}
