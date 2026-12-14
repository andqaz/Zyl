// Проверяет восстановление независимо от центрального каталога, отбрасывание
// испорченных данных и сохранность оригинала при конфликте имён.
package ziprepair

import (
	"archive/zip"
	"bytes"
	"io"
	"os"
	"path/filepath"
	"testing"
)

func fixture(t *testing.T) []byte {
	t.Helper()
	var buf bytes.Buffer
	z := zip.NewWriter(&buf)
	for _, name := range []string{"data/", "data/заметка.txt", "broken", "last", "../unsafe"} {
		method := uint16(zip.Store)
		if name == "data/заметка.txt" {
			method = zip.Deflate
		}
		w, err := z.CreateHeader(&zip.FileHeader{Name: name, Method: method})
		if err != nil {
			t.Fatal(err)
		}
		if name != "data/" {
			if _, err := io.WriteString(w, "payload-"+name+"PK\x07\x08"); err != nil {
				t.Fatal(err)
			}
		}
	}
	if err := z.Close(); err != nil {
		t.Fatal(err)
	}
	data := buf.Bytes()
	data[bytes.Index(data, []byte("payload-broken"))] ^= 1
	return data[:bytes.Index(data, []byte("PK\x01\x02"))]
}

// TestSalvage проверяет записи с дескрипторами, ложную сигнатуру внутри
// данных, разрыв сигнатуры на границе блока и повреждение в середине архива.
func TestSalvage(t *testing.T) {
	data := append(make([]byte, (128<<10)-2), fixture(t)...)
	dir := t.TempDir()
	src, dst := filepath.Join(dir, "bad.zip"), filepath.Join(dir, "new.zip")
	if err := os.WriteFile(src, data, 0600); err != nil {
		t.Fatal(err)
	}
	r, err := Recover(src, dst, nil)
	if err != nil || r.Recovered != 3 || r.Skipped != 2 {
		t.Fatal(r, err)
	}
	z, err := zip.OpenReader(dst)
	if err != nil {
		t.Fatal(err)
	}
	defer z.Close()
	if len(z.File) != 3 {
		t.Fatal(z.File)
	}
	for i, name := range []string{"data/", "data/заметка.txt", "last"} {
		f := z.File[i]
		if f.Name != name {
			t.Fatal(f.Name)
		}
		stream, err := f.Open()
		if err != nil {
			t.Fatal(err)
		}
		b, err := io.ReadAll(stream)
		stream.Close()
		if err != nil || (i != 0 && string(b) != "payload-"+name+"PK\x07\x08") {
			t.Fatal(err, string(b))
		}
	}
	if _, err := Recover(src, src, nil); err == nil {
		t.Fatal("source overwritten")
	}
	original, err := os.ReadFile(src)
	if err != nil || !bytes.Equal(original, data) {
		t.Fatal(err)
	}
}

// TestNoResult исключает публикацию пустого результата вместо повреждённого ZIP.
func TestNoResult(t *testing.T) {
	d := t.TempDir()
	src := filepath.Join(d, "source.zip")
	if err := os.WriteFile(src, []byte("PK\x03\x04short"), 0600); err != nil {
		t.Fatal(err)
	}
	if _, err := Recover(src, filepath.Join(d, "target.zip"), nil); err == nil {
		t.Fatal("empty archive")
	}
	if files, err := os.ReadDir(d); err != nil || len(files) != 1 {
		t.Fatal(files, err)
	}
}
