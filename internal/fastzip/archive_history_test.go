// Проверяет границы записанных диапазонов и совместимость упаковки с выходом
// в поток, когда повторное чтение архива невозможно.
package fastzip

import (
	"archive/zip"
	"bytes"
	"os"
	"path/filepath"
	"testing"
)

func TestArchiveHistoryRange(t *testing.T) {
	file, err := os.CreateTemp(t.TempDir(), "history")
	if err != nil {
		t.Fatal(err)
	}
	defer file.Close()
	writer := zip.NewWriter(file)
	h := newHistory(file, writer)
	src := bytes.Repeat([]byte("entry"), 4096)
	key := historyKey(src, false)
	out, err := writer.CreateRaw(&zip.FileHeader{Name: "sample", Method: zip.Store, UncompressedSize64: uint64(len(src)), CompressedSize64: uint64(len(src))})
	if err != nil {
		t.Fatal(err)
	}
	if _, err = out.Write(src); err != nil {
		t.Fatal(err)
	}
	if err = h.remember(key, src); err != nil {
		t.Fatal(err)
	}
	if got := h.read(key); !bytes.Equal(got, src) {
		t.Fatal("повторное чтение вернуло другие данные")
	}
	if _, err = file.WriteAt([]byte{'!'}, h.ranges[key].offset); err != nil {
		t.Fatal(err)
	}
	if got := h.read(key); got != nil {
		t.Fatal("принят изменившийся диапазон")
	}
	if err = writer.Close(); err != nil {
		t.Fatal(err)
	}
}

func TestArchiveHistoryMatchesStreamingOutput(t *testing.T) {
	if !nativeAvailable() {
		t.Skip("Нужна нативная библиотека Deflate")
	}
	root := t.TempDir()
	samples := []struct {
		name string
		size int
	}{
		{"small", historyMinimum}, {"split", 5 << 20}, {"stream", 9 << 20},
	}
	for _, s := range samples {
		data := make([]byte, s.size)
		for i := range data {
			data[i] = byte((i >> 5) ^ i ^ (i >> 17))
		}
		for _, prefix := range []string{"a", "b"} {
			if err := os.WriteFile(filepath.Join(root, prefix+s.name), data, 0600); err != nil {
				t.Fatal(err)
			}
		}
	}
	var stream bytes.Buffer
	if err := PackLevel(root, &stream, 8, 5); err != nil {
		t.Fatal(err)
	}
	out, err := os.CreateTemp(t.TempDir(), "result.zip")
	if err != nil {
		t.Fatal(err)
	}
	defer out.Close()
	if err = PackLevel(root, out, 8, 5); err != nil {
		t.Fatal(err)
	}
	got, err := os.ReadFile(out.Name())
	if err != nil || !bytes.Equal(stream.Bytes(), got) {
		t.Fatalf("байты ZIP различаются: %v", err)
	}
}
