// Проверяет ZIP-упаковку точки соединения NTFS без обхода её целевого каталога.
package fastzip

import (
	"archive/zip"
	"bytes"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestPackDirectoryJunction(t *testing.T) {
	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "source"), 0755); err != nil {
		t.Fatal(err)
	}
	// Назначение содержит сам junction: его обход зациклит упаковку.
	cmd := exec.Command("cmd.exe", "/d", "/c", "mklink", "/J", "source\\loop", "source")
	cmd.Dir = root
	if output, err := cmd.CombinedOutput(); err != nil {
		t.Fatalf("mklink: %v: %s", err, output)
	}
	var buf bytes.Buffer
	if err := PackProgress(filepath.Join(root, "source"), &buf, 1, 1, func(int) {}); err != nil {
		t.Fatal(err)
	}
	z, err := zip.NewReader(bytes.NewReader(buf.Bytes()), int64(buf.Len()))
	if err != nil {
		t.Fatal(err)
	}
	if len(z.File) != 1 || z.File[0].Name != "loop/" || !z.File[0].Mode().IsDir() ||
		!strings.HasPrefix(z.File[0].Comment, "Windows junction: ") {
		t.Fatalf("unexpected junction entry: %+v", z.File)
	}
}
