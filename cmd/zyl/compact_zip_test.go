// Сравнивает компактное чтение ZIP64 с archive/zip на границе счётчика
// записей и проверяет отказ от оптимизации при неоднозначных заголовках.
package main

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"io"
	"os"
	"strconv"
	"testing"
)

// TestCompactZIP проверяет имена, кодировку и флаги, включая последнюю запись.
func TestCompactZIP(t *testing.T) {
	var buf bytes.Buffer
	writer := zip.NewWriter(&buf)
	const count = 1 << 16
	for i := 0; i < count; i++ {
		h := &zip.FileHeader{Name: strconv.Itoa(i)}
		switch i {
		case 0:
			h.Name = "folder/"
		case count - 1:
			h.Name = "folder/Қазақша.txt"
			h.Flags = 1<<11 | 1
		}
		if _, err := writer.CreateRaw(h); err != nil {
			t.Fatal(err)
		}
	}
	if err := writer.Close(); err != nil {
		t.Fatal(err)
	}
	data := buf.Bytes()
	read := func() []memberInfo { return compactZIPCatalog(bytes.NewReader(data), int64(len(data))) }
	entries := read()
	if len(entries) != count || entries[0].AutoEncoding != "UTF-8" {
		t.Fatalf("получено %d записей", len(entries))
	}
	standard, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		t.Fatal(err)
	}
	for i, f := range standard.File {
		e := entries[i]
		if e.Name != f.Name || e.Size != f.UncompressedSize64 || e.Directory != f.Mode().IsDir() || e.Encrypted != (f.Flags&1 != 0) {
			t.Fatalf("запись %d: %+v", i, e)
		}
	}
	end := len(data) - zip64TailSize
	start := int(binary.LittleEndian.Uint64(data[end+48:]))
	for _, offset := range []int{end + 32, end + 48, end + 64, end + 96, start, start + zipHeaderSize} {
		data[offset] ^= 0x80
		if read() != nil {
			t.Errorf("ожидался полный разбор после изменения байта %d", offset)
		}
		data[offset] ^= 0x80
	}
}

// BenchmarkLargeCatalog измеряет выдачу каталога для окна по пути из ZYL_TEST_ZIP.
func BenchmarkLargeCatalog(b *testing.B) {
	path := os.Getenv("ZYL_TEST_ZIP")
	if path == "" {
		b.Skip("задайте ZYL_TEST_ZIP")
	}
	b.ReportAllocs()
	for b.Loop() {
		if err := emitCatalog(path, 0, nil, io.Discard, writeViewerCatalog); err != nil {
			b.Fatal(err)
		}
	}
}
