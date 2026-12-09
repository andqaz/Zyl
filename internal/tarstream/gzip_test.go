// Проверяет совместимость потока TAR.GZ со стандартным gzip, в том числе
// при разрыве заголовка TAR на границе двух последовательных членов gzip.
package tarstream

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"os"
	"path/filepath"
	"testing"
)

func TestReadConcatenatedTGZ(t *testing.T) {
	var plain bytes.Buffer
	tw := tar.NewWriter(&plain)
	const name = "данные.txt"
	const contents = "Қазақстан"
	if err := tw.WriteHeader(&tar.Header{Name: name, Size: int64(len(contents)), Mode: 0644}); err != nil {
		t.Fatal(err)
	}
	if _, err := tw.Write([]byte(contents)); err != nil {
		t.Fatal(err)
	}
	if err := tw.Close(); err != nil {
		t.Fatal(err)
	}
	var encoded bytes.Buffer
	for _, part := range [][]byte{plain.Bytes()[:100], plain.Bytes()[100:]} {
		w := gzip.NewWriter(&encoded)
		if _, err := w.Write(part); err != nil {
			t.Fatal(err)
		}
		if err := w.Close(); err != nil {
			t.Fatal(err)
		}
	}
	path := filepath.Join(t.TempDir(), "архив.TGZ")
	if err := os.WriteFile(path, encoded.Bytes(), 0600); err != nil {
		t.Fatal(err)
	}
	var got bytes.Buffer
	if err := ReadMember(path, name, &got); err != nil || got.String() != contents {
		t.Fatalf("read: %q, %v", got.String(), err)
	}
	if err := os.Truncate(path, int64(encoded.Len()-1)); err != nil {
		t.Fatal(err)
	}
	if err := ExtractFile(path, t.TempDir(), 2, nil); err == nil {
		t.Fatal("принят gzip с оборванным завершающим полем")
	}
}
