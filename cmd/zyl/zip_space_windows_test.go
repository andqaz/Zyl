// Проверяет обработку системной ошибки Windows при создании временного ZIP.
// Ошибка подаётся после успешной записи части файла, без заполнения диска пользователя.
package main

import (
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"syscall"
	"testing"
)

// TestZIPDiskFull проверяет удаление незавершённой копии и повторную запись на том же пути.
func TestZIPDiskFull(t *testing.T) {
	const diskFull = syscall.Errno(112) // ERROR_DISK_FULL
	dir := t.TempDir()
	dest := filepath.Join(dir, "archive.zip")
	original := []byte("original")
	if err := os.WriteFile(dest, original, 0600); err != nil {
		t.Fatal(err)
	}
	name, err := stageZIP(dest, func(w io.Writer) error {
		if _, err := w.Write(make([]byte, 65536)); err != nil {
			return err
		}
		return &os.PathError{Op: "write", Path: dest, Err: diskFull}
	})
	if name != "" || !errors.Is(err, diskFull) {
		t.Fatalf("name=%q err=%v", name, err)
	}
	files, err := os.ReadDir(dir)
	if err != nil || len(files) != 1 {
		t.Fatalf("files=%v err=%v", files, err)
	}
	got, err := os.ReadFile(dest)
	if err != nil || !bytes.Equal(original, got) {
		t.Fatal("исходный файл изменён", err)
	}
	name, err = stageZIP(dest, func(w io.Writer) error { _, err := w.Write(original); return err })
	if err != nil || name == dest {
		t.Fatalf("name=%q err=%v", name, err)
	}
}
