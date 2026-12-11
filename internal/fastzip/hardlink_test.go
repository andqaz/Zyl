// Проверяет сохранение всех имён жёстких ссылок и различение независимых
// файлов с одинаковыми метаданными при последовательной и параллельной упаковке.
package fastzip

import (
	"archive/zip"
	"bytes"
	"io"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestPackHardlinksAndIndependentFiles(t *testing.T) {
	root := t.TempDir()
	stamp := time.Unix(1700000000, 0)
	want := make(map[string][]byte)
	for _, group := range []string{"a", "b"} {
		data := bytes.Repeat([]byte(group), 1024)
		original := filepath.Join(root, group+"0")
		if err := os.WriteFile(original, data, 0600); err != nil {
			t.Fatal(err)
		}
		if err := os.Chtimes(original, stamp, stamp); err != nil {
			t.Fatal(err)
		}
		want[group+"0"] = data
		for _, suffix := range []string{"1", "2", "3"} {
			name := group + suffix
			if err := os.Link(original, filepath.Join(root, name)); err != nil {
				t.Skipf("hard links unavailable: %v", err)
			}
			want[name] = data
		}
	}
	for _, workers := range []int{1, 4} {
		var out bytes.Buffer
		if err := PackLevel(root, &out, workers, 5); err != nil {
			t.Fatal(err)
		}
		z, err := zip.NewReader(bytes.NewReader(out.Bytes()), int64(out.Len()))
		if err != nil {
			t.Fatal(err)
		}
		if len(z.File) != len(want) {
			t.Fatalf("got %d entries, want %d", len(z.File), len(want))
		}
		for name, expected := range want {
			f, err := z.Open(name)
			if err != nil {
				t.Fatal(err)
			}
			got, err := io.ReadAll(f)
			f.Close()
			if err != nil || !bytes.Equal(got, expected) {
				t.Fatalf("workers=%d name=%s read=%v", workers, name, err)
			}
		}
	}
}
