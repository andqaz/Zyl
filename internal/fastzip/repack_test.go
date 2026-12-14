// Сверяет прямую запись ZIP с декодером Go без обращения к диску.
// Проверяет пустые каталоги, Unicode, нулевые файлы и повреждённые данные.
package fastzip

import (
	"archive/zip"
	"bytes"
	"io"
	"testing"
)

// TestDirectRoundTrip сохраняет структуру, данные и проверку CRC на всех уровнях.
func TestDirectRoundTrip(t *testing.T) {
	files := map[string][]byte{"пусто/": nil, "sub/мәтін.txt": []byte("қазақ"), "zero": nil, "entry.dat": bytes.Repeat([]byte("abc"), 100000), "large": bytes.Repeat([]byte("Z"), MaxRepackEntry+1)}
	var source bytes.Buffer
	w := zip.NewWriter(&source)
	for name, data := range files {
		f, err := w.Create(name)
		if err != nil {
			t.Fatal(err)
		}
		if len(data) != 0 {
			if _, err = f.Write(data); err != nil {
				t.Fatal(err)
			}
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	reader := func(b *bytes.Buffer) *zip.Reader {
		z, err := zip.NewReader(bytes.NewReader(b.Bytes()), int64(b.Len()))
		if err != nil {
			t.Fatal(err)
		}
		return z
	}
	z := reader(&source)
	for _, level := range []int{1, 5, 9} {
		var out bytes.Buffer
		if err := Repack(&out, z.File, level, nil); err != nil {
			t.Fatal(err)
		}
		seen := map[string]bool{}
		for _, entry := range reader(&out).File {
			want, ok := files[entry.Name]
			if !ok || seen[entry.Name] {
				t.Fatal(entry.Name)
			}
			seen[entry.Name] = true
			stream, err := entry.Open()
			if err != nil {
				t.Fatal(err)
			}
			data, err := io.ReadAll(stream)
			stream.Close()
			if err != nil || !bytes.Equal(data, want) {
				t.Fatalf("%s: %v", entry.Name, err)
			}
		}
		if len(seen) != len(files) {
			t.Fatal("потеря записей")
		}
	}
	for _, entry := range z.File {
		if entry.Name == "entry.dat" {
			entry.CRC32 = 0
			if _, err := ReadMember(entry); err == nil {
				t.Fatal("не проверена CRC")
			}
			entry.UncompressedSize64 = MaxRepackEntry + 1
			if _, err := ReadMember(entry); err == nil {
				t.Fatal("превышен предел записи")
			}
		}
	}
	if err := Repack(io.Discard, z.File, 0, nil); err == nil {
		t.Fatal("уровень")
	}
}
