// Имитирует ошибки диска и отказ записи без изменения прав и заполнения
// реального тома. Проверяет передачу ошибки из ZIP-писателя до PackLevel.
package fastzip

import (
	"bytes"
	"errors"
	"math/rand"
	"os"
	"path/filepath"
	"syscall"
	"testing"
)

type failingOutput struct {
	remaining int
	cause     error
}

// Write принимает данные до заданной границы и возвращает ошибку устройства.
func (w *failingOutput) Write(data []byte) (int, error) {
	n := min(w.remaining, len(data))
	w.remaining -= n
	if n < len(data) {
		return n, w.cause
	}
	return n, nil
}

// TestPackOutputFailure проверяет ошибки в начале, в данных и в конце ZIP.
func TestPackOutputFailure(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "input.bin")
	data := make([]byte, 128<<10)
	if _, err := rand.New(rand.NewSource(141)).Read(data); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	var ref bytes.Buffer
	if err := PackLevel(dir, &ref, 2, 5); err != nil {
		t.Fatal(err)
	}
	for _, cause := range []error{syscall.ENOSPC, os.ErrPermission, syscall.ENODEV} {
		for _, at := range []int{0, ref.Len() / 2, ref.Len() - 1} {
			out := &failingOutput{at, cause}
			if err := PackLevel(dir, out, 2, 5); !errors.Is(err, cause) {
				t.Fatalf("позиция %d, ожидалась %v, получена %v", at, cause, err)
			}
		}
	}
	if got, err := os.ReadFile(path); err != nil || !bytes.Equal(got, data) {
		t.Fatalf("изменён исходный файл: %v", err)
	}
}
