// Проверка независимого параллельного чтения ZIP и сохранения границ файлов.
package unpack

import (
	"archive/zip"
	"bytes"
	"fmt"
	"os"
	"path/filepath"
	"testing"
)

func TestParallelZIP(t *testing.T) {
	source := filepath.Join(t.TempDir(), "input.zip")
	f, err := os.Create(source)
	if err != nil {
		t.Fatal(err)
	}
	z := zip.NewWriter(f)
	const count = 16
	for i := range count {
		w, err := z.Create(fmt.Sprintf("group/entry-%d", i))
		if err != nil {
			t.Fatal(err)
		}
		if _, err = w.Write(bytes.Repeat([]byte{byte(i)}, 65536)); err != nil {
			t.Fatal(err)
		}
	}
	if err = z.Close(); err != nil {
		t.Fatal(err)
	}
	if err = f.Close(); err != nil {
		t.Fatal(err)
	}
	dest := t.TempDir()
	if err = Extract(source, dest, 8); err != nil {
		t.Fatal(err)
	}
	for i := range count {
		got, err := os.ReadFile(filepath.Join(dest, fmt.Sprintf("group/entry-%d", i)))
		if err != nil || !bytes.Equal(got, bytes.Repeat([]byte{byte(i)}, 65536)) {
			t.Fatalf("не совпала запись %d: %v", i, err)
		}
	}
}
