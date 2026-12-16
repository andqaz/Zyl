// Проверяет договор двоичного формата между командой catalog и Win32,
// включая точный размер ZIP64 и ошибки на последнем сбросе буфера.
package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"io"
	"testing"
	"time"
)

// TestViewerCatalog проверяет порядок полей, длину UTF-8, кодировку и флаги.
func TestViewerCatalog(t *testing.T) {
	var output bytes.Buffer
	entries := []memberInfo{{Name: "Қ", Size: 1<<60 | 1, CodePage: 866, AutoEncoding: "DOS", Encrypted: true}, {Name: "a/", Directory: true}}
	if err := writeViewerCatalog(&output, entries); err != nil {
		t.Fatal(err)
	}
	want := []byte{
		'Z', 'Y', 'C', '1', 2, 0, 0, 0, 3, 0, 0, 0, 'D', 'O', 'S',
		1, 0, 0, 0, 0, 0, 0, 16, 98, 3, 0, 0, 2, 0, 0, 0, 2, 0xd2, 0x9a,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 1, 'a', '/',
	}
	if !bytes.Equal(output.Bytes(), want) {
		t.Fatalf("каталог %x", output.Bytes())
	}
}

// TestViewerCatalogClosedPipe проверяет отказ получателя при пустом и большом каталоге.
func TestViewerCatalogClosedPipe(t *testing.T) {
	for _, n := range []int{0, 5000} {
		r, w := io.Pipe()
		r.Close()
		err := writeViewerCatalog(w, make([]memberInfo, n))
		w.Close()
		if !errors.Is(err, io.ErrClosedPipe) {
			t.Fatal(err)
		}
	}
}

// TestViewerCatalogDates сверяет оба формата и календарную дату на границе суток.
func TestViewerCatalogDates(t *testing.T) {
	when := time.Date(2024, 2, 29, 0, 1, 0, 0, time.FixedZone("local", 5*3600))
	if catalogDay(time.Time{}) != 0 || catalogDay(when) != 20240229 {
		t.Fatal("calendar day")
	}
	entries := []memberInfo{{Name: "example", Size: 7, modifiedDay: catalogDay(when)}}
	var old, current, plain bytes.Buffer
	if err := writeViewerCatalog(&old, entries); err != nil {
		t.Fatal(err)
	}
	if err := writeDatedCatalog(&current, entries); err != nil {
		t.Fatal(err)
	}
	if err := writeMembers(&plain, entries); err != nil {
		t.Fatal(err)
	}
	a, b := old.Bytes(), current.Bytes()
	const dateOffset = 12 + 8 + 4 // Заголовок без подписи кодировки, размер и кодовая страница.
	if len(a) != dateOffset+5+len("example") || len(b) != len(a)+4 ||
		string(a[:4]) != "ZYC1" || string(b[:4]) != "ZYC2" ||
		binary.LittleEndian.Uint32(b[dateOffset:]) != 20240229 ||
		!bytes.Equal(a[4:dateOffset], b[4:dateOffset]) || !bytes.Equal(a[dateOffset:], b[dateOffset+4:]) {
		t.Fatalf("unexpected catalog rows %x %x", a, b)
	}
	if bytes.Contains(plain.Bytes(), []byte("20240229")) {
		t.Fatal("unexpected date in JSON")
	}
	t.Setenv("ZYL_APPKIT_CATALOG", "1")
	plain.Reset()
	if err := writeMembers(&plain, entries); err != nil || !bytes.Contains(plain.Bytes(), []byte(`"ModifiedDay":20240229`)) {
		t.Fatalf("AppKit date missing: %s, %v", plain.String(), err)
	}
}
