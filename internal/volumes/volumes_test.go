// Проверка границ томов, безопасной публикации и сборки архива.
// Использует реальные временные каталоги без внешних кодировщиков.
package volumes

import (
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"testing"
)

// TestBoundaries проверяет разбиение в середине записи и на границе тома.
func TestBoundaries(t *testing.T) {
	for _, size := range []int{1, 4, 5, 8, 9, 13} {
		data := bytes.Repeat([]byte{42}, size)
		dir := t.TempDir()
		base := filepath.Join(dir, "данные.ZIP")
		err := Create(filepath.Join(dir, "tmp"), base, 4, func(out io.Writer) error {
			if _, err := out.Write(data[:1]); err != nil {
				return err
			}
			_, err := out.Write(data[1:])
			return err
		})
		if err != nil {
			t.Fatal(err)
		}
		n, err := countParts(base)
		if err != nil || n != (size+3)/4 {
			t.Fatal(n, err)
		}
		joined, err := Join(part(base, n), dir)
		if err != nil {
			t.Fatal(err)
		}
		got, err := os.ReadFile(joined)
		if err != nil || !bytes.Equal(data, got) {
			t.Fatal(got, err)
		}
	}
}

// TestMissing проверяет пропуск внутреннего тома и очистку временной копии.
func TestMissing(t *testing.T) {
	dir := t.TempDir()
	base := filepath.Join(dir, "test.7z")
	for _, n := range []int{1, 3} {
		if err := os.WriteFile(part(base, n), []byte{1}, 0600); err != nil {
			t.Fatal(err)
		}
	}
	if _, err := Join(part(base, 1), dir); !errors.Is(err, os.ErrNotExist) {
		t.Fatal(err)
	}
	files, err := os.ReadDir(dir)
	if err != nil || len(files) != 2 {
		t.Fatal(files, err)
	}
}

// TestConflict имитирует появление чужого тома во время кодирования.
func TestConflict(t *testing.T) {
	dir := t.TempDir()
	base := filepath.Join(dir, "test.zip")
	err := Create(filepath.Join(dir, "tmp"), base, 1, func(out io.Writer) error {
		if _, err := out.Write([]byte("abc")); err != nil {
			return err
		}
		return os.WriteFile(part(base, 2), []byte("keep"), 0600)
	})
	if err == nil {
		t.Fatal("conflict ignored")
	}
	data, err := os.ReadFile(part(base, 2))
	if err != nil || string(data) != "keep" {
		t.Fatal(string(data), err)
	}
	for _, i := range []int{1, 3} {
		if _, err := os.Stat(part(base, i)); !os.IsNotExist(err) {
			t.Fatal(i, err)
		}
	}
}

// TestNames исключает распознавание обычных числовых расширений как томов.
func TestNames(t *testing.T) {
	for _, name := range []string{"x.001", "x.zip.000", "x.7z.0001", "x.zip.01", "x.zip.-01"} {
		if _, ok := Base(name); ok {
			t.Fatal(name)
		}
	}
	if base, ok := Base("x.7z.1000"); !ok || base != "x.7z" {
		t.Fatal(base)
	}
}

// TestParallelRead проверяет одновременные диапазоны и короткое чтение в конце серии.
func TestParallelRead(t *testing.T) {
	dir := t.TempDir()
	base := filepath.Join(dir, "пример.zip")
	data := []byte("0123456789abcde")
	err := Create(filepath.Join(dir, "tmp"), base, 4, func(out io.Writer) error {
		_, err := out.Write(data)
		return err
	})
	if err != nil {
		t.Fatal(err)
	}
	r, err := Open(part(base, 2))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		if err := r.Close(); err != nil {
			t.Error(err)
		}
	})
	for off := range len(data) + 1 {
		t.Run(strconv.Itoa(off), func(t *testing.T) {
			t.Parallel()
			dst := make([]byte, 10)
			n, err := r.ReadAt(dst, int64(off))
			expected := data[off:min(len(data), off+len(dst))]
			if n != len(expected) || !bytes.Equal(dst[:n], expected) || (n < len(dst) && err != io.EOF) || (n == len(dst) && err != nil) {
				t.Fatal(n, err)
			}
		})
	}
}
