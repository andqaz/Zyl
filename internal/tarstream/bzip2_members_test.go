// Проверяет перестановку файлов на границах пакетов и каталогов.
// Сравнивает метаданные и содержимое TAR с обычным писателем независимо от порядка записей.
package tarstream

import (
	"archive/tar"
	"bytes"
	"crypto/sha256"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"reflect"
	"testing"
	"time"
)

func TestBzip2BatchPreservesMembers(t *testing.T) {
	dir := t.TempDir()
	for _, sub := range []string{"a", "b", "пустой"} {
		if err := os.Mkdir(filepath.Join(dir, sub), 0700); err != nil {
			t.Fatal(err)
		}
	}
	for i := 0; i < bzip2BatchSize+9; i++ {
		group := "a"
		if i >= bzip2BatchSize+2 {
			group = "b"
		}
		size := i * 57
		if i == 12 {
			size = 1 << 20
		}
		name := filepath.Join(dir, group, fmt.Sprintf("файл-%03d", i))
		if err := os.WriteFile(name, bytes.Repeat([]byte{byte(i)}, size), 0600); err != nil {
			t.Fatal(err)
		}
	}
	// На NTFS время каталога после создания файлов может уточниться между
	// двумя обходами. Задаём разные фиксированные даты после наполнения дерева.
	for i, sub := range []string{"a", "b", "пустой"} {
		stamp := time.Unix(1700000000+int64(i), 0)
		if err := os.Chtimes(filepath.Join(dir, sub), stamp, stamp); err != nil {
			t.Fatal(err)
		}
	}
	type entry struct {
		kind              byte
		mode, size, mtime int64
		hash              [32]byte
	}
	snapshot := func(write func(*tar.Writer) error) map[string]entry {
		t.Helper()
		var buf bytes.Buffer
		tw := tar.NewWriter(&buf)
		if err := write(tw); err != nil {
			t.Fatal(err)
		}
		if err := tw.Close(); err != nil {
			t.Fatal(err)
		}
		tr := tar.NewReader(&buf)
		result := map[string]entry{}
		for {
			h, err := tr.Next()
			if err == io.EOF {
				return result
			}
			if err != nil {
				t.Fatal(err)
			}
			if _, exists := result[h.Name]; exists {
				t.Fatalf("повтор имени %q", h.Name)
			}
			data, err := io.ReadAll(tr)
			if err != nil {
				t.Fatal(err)
			}
			result[h.Name] = entry{h.Typeflag, h.Mode, h.Size, h.ModTime.Unix(), sha256.Sum256(data)}
		}
	}
	original := snapshot(func(w *tar.Writer) error { return writeMembers(w, dir, 4, nil, nil) })
	ordered := snapshot(func(w *tar.Writer) error { return writeBzip2Members(w, dir, 4, nil) })
	if !reflect.DeepEqual(original, ordered) {
		for name, want := range original {
			if got, ok := ordered[name]; !ok || got != want {
				t.Errorf("%q: исходная запись %+v, после перестановки %+v", name, want, got)
			}
		}
		t.Fatalf("после перестановки изменились записи TAR (%d → %d)", len(original), len(ordered))
	}
}
