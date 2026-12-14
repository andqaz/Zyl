// Проверяет публикацию потоковых архивов через команду pack.
// Испытания выполняются в изолированном каталоге и не требуют внешних кодеков.
package main

import (
	"os"
	"path/filepath"
	"testing"
)

// TestPackPublication проверяет очистку после ошибки писателя и защиту готового архива.
func TestPackPublication(t *testing.T) {
	for _, suffix := range []string{".zip", ".tar.gz"} {
		t.Run(suffix, func(t *testing.T) {
			dir := t.TempDir()
			source := filepath.Join(dir, "input.txt")
			target := filepath.Join(dir, "archive"+suffix)
			if err := os.WriteFile(source, []byte("Zyl"), 0600); err != nil {
				t.Fatal(err)
			}
			create := func(level int) error {
				return pack(source, target, false, 1, level, false, false, packOptions{})
			}
			if err := create(99); err == nil {
				t.Fatal("недопустимый уровень принят")
			}
			if entries, err := os.ReadDir(dir); err != nil || len(entries) != 1 {
				t.Fatalf("после ошибки остались файлы %v, ошибка чтения %v", entries, err)
			}
			if err := create(1); err != nil {
				t.Fatal(err)
			}
			original, err := os.Stat(target)
			if err != nil || original.Size() == 0 {
				t.Fatalf("архив не создан: %v", err)
			}
			if err := create(1); err == nil {
				t.Fatal("повторная публикация должна завершиться ошибкой")
			}
			if current, err := os.Stat(target); err != nil || !os.SameFile(original, current) {
				t.Fatalf("исходный архив заменён: %v", err)
			}
			if entries, err := os.ReadDir(dir); err != nil || len(entries) != 2 {
				t.Fatalf("после публикации остались файлы %v, ошибка чтения %v", entries, err)
			}
		})
	}
}
