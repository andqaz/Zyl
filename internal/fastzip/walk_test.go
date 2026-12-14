// Проверяет обход источников ZIP относительно filepath.WalkDir, включая
// границы порций, прекращение обхода и изменение числа файлов.
package fastzip

import (
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"slices"
	"testing"
)

// TestBatchBoundary проверяет допустимые перестановки и пересечение диапазонов имён.
func TestBatchBoundary(t *testing.T) {
	if high, ok := batchBoundary("a", []string{"d", "b", "c"}); !ok || high != "d" {
		t.Fatal("неверная граница порции")
	}
	for _, name := range []string{"a", "A", "0"} {
		if _, ok := batchBoundary("a", []string{"z", name}); ok {
			t.Fatalf("пропущено пересечение %q", name)
		}
	}
}

// TestWalkSources проверяет лексикографический порядок в дереве и одиночный файл.
func TestWalkSources(t *testing.T) {
	root := t.TempDir()
	for _, name := range []string{"empty", "папка"} {
		if err := os.Mkdir(filepath.Join(root, name), 0755); err != nil {
			t.Fatal(err)
		}
	}
	for _, name := range []string{"папка/бір", "z", "a", "B"} {
		if err := os.WriteFile(filepath.Join(root, name), []byte(name), 0644); err != nil {
			t.Fatal(err)
		}
	}
	for _, path := range []string{root, filepath.Join(root, "a")} {
		var want, got []string
		err := filepath.WalkDir(path, func(name string, d fs.DirEntry, err error) error {
			want = append(want, name)
			return err
		})
		if err != nil {
			t.Fatal(err)
		}
		err = walkSources(path, func(name string, info fs.FileInfo, err error) error {
			got = append(got, name)
			return err
		})
		if err != nil || !slices.Equal(got, want) {
			t.Fatalf("обход %v, ожидалось %v, ошибка %v", got, want, err)
		}
	}
}

// TestWalkBatches проверяет прерывание по ошибке писателя и изменение каталога.
func TestWalkBatches(t *testing.T) {
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "one"), nil, 0644); err != nil {
		t.Fatal(err)
	}
	stop := errors.New("остановка")
	if err := walkBatches(root, 1, func(string, fs.FileInfo, error) error { return stop }); !errors.Is(err, stop) {
		t.Fatal(err)
	}
	for _, count := range []int{0, 2} {
		if err := walkBatches(root, count, func(string, fs.FileInfo, error) error { return nil }); err == nil {
			t.Fatalf("не обнаружено изменение числа файлов с %d", count)
		}
	}
}
