// Проверяет допуск записей к прямой конвертации до создания файла результата.
package main

import (
	"archive/zip"
	"bufio"
	"bytes"
	"encoding/binary"
	"io"
	"os"
	"testing"
)

// TestDirectEligibility проверяет пути, неподдерживаемые методы, ссылки и лимит памяти.
func TestDirectEligibility(t *testing.T) {
	member := func(name string) *zip.File {
		return &zip.File{FileHeader: zip.FileHeader{Name: name, Method: zip.Deflate}}
	}
	bad := member("текст")
	bad.Flags = 1
	link := member("link")
	link.SetMode(os.ModeSymlink | 0777)
	unsupported := member("method")
	unsupported.Method = 99
	for _, files := range [][]*zip.File{{bad}, {link}, {unsupported}, {member("../out")}, {member("a/b"), member("a")}, {member("a"), member("A")}, {member("a\\b")}, {member("x:y")}, {member("a//b")}} {
		if directEntries(files, false) {
			t.Fatal(files[0].Name)
		}
	}
	files := []*zip.File{member("a"), member("b"), member("c"), member("d"), member("e")}
	for _, f := range files {
		f.UncompressedSize64 = 8 << 20
	}
	if !directEntries(files[:4], true) || !directEntries(files, true) || !directEntries(files, false) {
		t.Fatal("большой план 7z")
	}
	files[0].UncompressedSize64++
	if !directEntries(files, true) || !directEntries(files, false) {
		t.Fatal("слишком большая запись")
	}
}

// TestSevenRequests проверяет перестановку, повторное чтение и обрыв канала.
func TestSevenRequests(t *testing.T) {
	files := []sevenMember{
		{Name: "a", UncompressedSize64: 1, open: func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewBufferString("a")), nil }},
		{Name: "b", UncompressedSize64: 1, open: func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewBufferString("b")), nil }},
	}
	var input, output bytes.Buffer
	for _, i := range []uint32{1, 1, 0} {
		if err := binary.Write(&input, binary.LittleEndian, 0x5a790000^i); err != nil {
			t.Fatal(err)
		}
	}
	if err := serveSeven(&input, &output, files); err != nil || output.String() != "bba" {
		t.Fatalf("%s: %v", output.String(), err)
	}
	for _, b := range [][]byte{nil, {0}, {0, 0, 0, 0}, {2, 0, 121, 90}} {
		if err := serveSeven(bytes.NewReader(b), io.Discard, files); err == nil {
			t.Fatal("принят повреждённый запрос")
		}
	}
}

// TestStreamHeader проверяет передачу старшей части длины без создания файла на 4 ГиБ.
func TestStreamHeader(t *testing.T) {
	const size = 1<<32 + 73
	var raw bytes.Buffer
	writer := bufio.NewWriter(&raw)
	if err := writeSevenInput(writer, []sevenMember{{Name: "x", UncompressedSize64: size}}, false); err != nil {
		t.Fatal(err)
	}
	if err := writer.Flush(); err != nil {
		t.Fatal(err)
	}
	var words [7]uint32
	if err := binary.Read(&raw, binary.LittleEndian, &words); err != nil {
		t.Fatal(err)
	}
	if words[0] != 1 || words[1] != 1 || words[2] != 73 || words[6] != 1 {
		t.Fatalf("заголовок %v", words)
	}
}

// TestStreamLength отбрасывает обрыв, лишние байты и ошибочную нулевую CRC.
func TestStreamLength(t *testing.T) {
	var wrong uint32
	for _, size := range []uint64{2, 3, 4} {
		f := sevenMember{UncompressedSize64: size, open: func() (io.ReadCloser, error) { return io.NopCloser(bytes.NewBufferString("abc")), nil }}
		if size == 3 {
			f.checksum = &wrong
		}
		if err := f.transfer(io.Discard, make([]byte, 2)); err == nil {
			t.Fatal(size)
		}
	}
}

// TestSevenBatch проверяет порядок, границы и однократную выдачу групп записей.
func TestSevenBatch(t *testing.T) {
	for _, tc := range []struct {
		frames []uint32
		valid  bool
	}{
		{[]uint32{2 << 17}, true},
		{[]uint32{3 << 17}, false},
		{[]uint32{1 << 17, 1, 2}, false},
		{[]uint32{0}, false},
		{[]uint32{32 << 17}, false},
	} {
		var frames bytes.Buffer
		for _, frame := range tc.frames {
			if err := binary.Write(&frames, binary.LittleEndian, frame^0x5a790000); err != nil {
				t.Fatal(err)
			}
		}
		var sent []byte
		flushes := 0
		err := serveRequests(&frames, make([]bool, 3), func(i int) error {
			sent = append(sent, byte(i))
			return nil
		}, func() error {
			flushes++
			return nil
		})
		if (err == nil) != tc.valid || tc.valid && (flushes != 1 || !bytes.Equal(sent, []byte{0, 1, 2})) {
			t.Fatalf("frames=%v sent=%v flushes=%d err=%v", tc.frames, sent, flushes, err)
		}
	}
}

// TestSevenUnicodeHeader проверяет многобайтный путь и суррогатную пару
// в обоих вариантах протокола при буфере меньше заголовка.
func TestSevenUnicodeHeader(t *testing.T) {
	for _, buffered := range []bool{true, false} {
		var raw bytes.Buffer
		w := bufio.NewWriterSize(&raw, 8)
		if err := writeSevenInput(w, []sevenMember{{Name: "Я/📁/"}}, buffered); err != nil {
			t.Fatal(err)
		}
		if err := w.Flush(); err != nil {
			t.Fatal(err)
		}
		offset := 24
		if !buffered {
			offset += 4
		}
		data := raw.Bytes()
		if binary.LittleEndian.Uint32(data[4:]) != 4 || !bytes.Equal(data[offset:], []byte{0x2f, 4, 92, 0, 0x3d, 0xd8, 0xc1, 0xdc}) {
			t.Fatalf("заголовок %x", data)
		}
	}
}
