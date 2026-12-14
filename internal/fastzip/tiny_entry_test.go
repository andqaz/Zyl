// Проверяет чтение коротких ZIP-записей, включая изменения размера
// между перечислением каталога и открытием файла работником.
package fastzip

import (
	"bytes"
	"compress/flate"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"testing"
)

func TestTinyEntry(t *testing.T) {
	file := filepath.Join(t.TempDir(), "tiny")
	for _, n := range []int{0, 1, 2, 3, 4, 63, 64} {
		data := bytes.Repeat([]byte{0xab}, n)
		if err := os.WriteFile(file, data, 0600); err != nil {
			t.Fatal(err)
		}
		info, err := os.Stat(file)
		if err != nil {
			t.Fatal(err)
		}
		header, err := sourceHeader(file, info)
		if err != nil {
			t.Fatal(err)
		}
		pack := func() result {
			return prepare(entry{file, *header}, pools[5], nil, &contentCache{}, 5, make(chan struct{}, 1))
		}
		r := pack()
		if r.err != nil || r.header.CRC32 != crc32.ChecksumIEEE(data) {
			t.Fatalf("%d: %v", n, r.err)
		}
		got := r.data
		if r.header.Method != 0 {
			reader := flate.NewReader(bytes.NewReader(r.data))
			got, err = io.ReadAll(reader)
			reader.Close()
			if err != nil {
				t.Fatal(err)
			}
		}
		if !bytes.Equal(data, got) {
			t.Fatalf("payload mismatch at %d", n)
		}
		if err := os.WriteFile(file, append(data, 1), 0600); err != nil {
			t.Fatal(err)
		}
		if pack().err == nil {
			t.Fatalf("missed growth at %d", n)
		}
		if n > 0 {
			if err := os.Truncate(file, int64(n-1)); err != nil {
				t.Fatal(err)
			}
			if pack().err == nil {
				t.Fatalf("missed truncation at %d", n)
			}
		}
	}
}
