// Регрессии потоковой и параллельной упаковки, совместимости имён и выбора методов.
package fastzip

import (
	"archive/zip"
	"bytes"
	"io"
	"math/rand"
	"os"
	"path/filepath"
	"testing"
)

func TestRoundTrip(t *testing.T) {
	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "空"), 0700); err != nil {
		t.Fatal(err)
	}
	noise := make([]byte, 1<<20)
	rand.New(rand.NewSource(7)).Read(noise)
	large := bytes.Repeat([]byte("архив"), memoryEntryLimit/10+42)
	files := map[string][]byte{"Қазақша-日本語.txt": large, "random.bin": noise, "zero": nil, "small.txt": bytes.Repeat([]byte("text"), 32768)}
	for name, data := range files {
		if err := os.WriteFile(filepath.Join(root, name), data, 0600); err != nil {
			t.Fatal(err)
		}
	}
	var out bytes.Buffer
	if err := Pack(root, &out, 0); err != nil {
		t.Fatal(err)
	}
	z, err := zip.NewReader(bytes.NewReader(out.Bytes()), int64(out.Len()))
	if err != nil {
		t.Fatal(err)
	}
	if len(z.File) != len(files)+1 {
		t.Fatalf("число записей: %d", len(z.File))
	}
	for _, item := range z.File {
		if item.Name == "空/" {
			continue
		}
		want, ok := files[item.Name]
		if !ok {
			t.Fatal(item.Name)
		}
		reader, err := item.Open()
		if err != nil {
			t.Fatal(err)
		}
		got, err := io.ReadAll(reader)
		reader.Close()
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("%s: %v", item.Name, err)
		}
		if item.Method != zip.Deflate {
			t.Fatal("ожидался Deflate")
		}
	}
}
