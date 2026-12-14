// Проверяет совместную работу нативного Deflate, стандартной проверки дескриптора ZIP
// и восстановления метаданных файла через открытый дескриптор Windows.
package unpack

import (
	"archive/zip"
	"bytes"

	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestWindowsZIPDescriptorAndMetadata(t *testing.T) {
	data := bytes.Repeat([]byte("archive-entry/"), 700000)
	var archive bytes.Buffer
	writer := zip.NewWriter(&archive)
	stamp := time.Date(2020, 2, 3, 4, 5, 6, 0, time.UTC)
	header := zip.FileHeader{Name: "sample.bin", Method: zip.Deflate, Modified: stamp}
	header.SetMode(0444)
	entry, err := writer.CreateHeader(&header)
	if err != nil {
		t.Fatal(err)
	}
	if _, err = entry.Write(data); err != nil {
		t.Fatal(err)
	}
	if err = writer.Close(); err != nil {
		t.Fatal(err)
	}
	contents := archive.Bytes()
	descriptor := bytes.LastIndex(contents, []byte{'P', 'K', 7, 8})
	if descriptor < 0 {
		t.Fatal("нет дескриптора")
	}
	for _, broken := range []bool{false, true} {
		if broken {
			contents[descriptor+4] ^= 1
		}
		source := filepath.Join(t.TempDir(), "input.zip")
		if err = os.WriteFile(source, contents, 0600); err != nil {
			t.Fatal(err)
		}
		out := t.TempDir()
		var completed int
		err = ExtractProgress(source, out, 8, func(percent int) { completed = percent })
		if broken {
			if err == nil {
				t.Fatal("принят неверный CRC в дескрипторе")
			}
			if completed == 100 {
				t.Fatal("ошибка CRC после сообщения о завершении")
			}
			continue
		}
		if err != nil {
			t.Fatal(err)
		}
		path := filepath.Join(out, "sample.bin")
		t.Cleanup(func() { _ = os.Chmod(path, 0600) })
		st, err := os.Stat(path)
		if err != nil {
			t.Fatal(err)
		}
		if st.Mode().Perm()&0200 != 0 || !st.ModTime().Equal(stamp) || completed != 100 {
			t.Fatalf("метаданные %v %v, прогресс %d", st.Mode(), st.ModTime(), completed)
		}
		actual, err := os.ReadFile(path)
		if err != nil || !bytes.Equal(actual, data) {
			t.Fatal("содержимое изменилось", err)
		}
	}
}
