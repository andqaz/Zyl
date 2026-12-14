// Проверяет передачу записей SDK вне порядка, сбои декодера и очистку
// временных данных без привязки к наличию нативного кодировщика Windows.
package main

import (
	"archive/zip"
	"bytes"
	"errors"
	"io"
	"os"
	"testing"
)

func streamFixture(name string, data []byte) sevenMember {
	return sevenMember{Name: name, UncompressedSize64: uint64(len(data)), mode: 0644, open: func() (io.ReadCloser, error) {
		return io.NopCloser(bytes.NewReader(data)), nil
	}}
}

// TestStreamOrder получает сначала последнюю запись, заставляя декодер
// отложить один файл в памяти, а другой — на диске.
func TestStreamOrder(t *testing.T) {
	items := []sevenMember{streamFixture("short", []byte("abc")), streamFixture("large", bytes.Repeat([]byte("x"), 3<<20)), streamFixture("last", []byte("end"))}
	i := 0
	src := orderedSource{pending: make(map[int]func() (io.ReadCloser, error)), directory: t.TempDir(), buf: make([]byte, 1024), next: func() (sevenMember, error, bool) {
		if i == len(items) {
			return sevenMember{}, nil, false
		}
		i++
		return items[i-1], nil, true
	}}
	src.prepare(items)
	defer func() {
		if src.spill != nil {
			if err := src.spill.Close(); err != nil {
				t.Error(err)
			}
		}
	}()
	for _, id := range []int{2, 0, 1} {
		member, err := src.open(id)
		if err != nil {
			t.Fatal(err)
		}
		input, err := member.open()
		if err != nil {
			t.Fatal(err)
		}
		got, err := io.ReadAll(input)
		if err != nil {
			t.Fatal(err)
		}
		if err = input.Close(); err != nil {
			t.Fatal(err)
		}
		var expected bytes.Buffer
		if err = items[id].transfer(&expected, src.buf); err != nil || !bytes.Equal(got, expected.Bytes()) {
			t.Fatal(id, err)
		}
	}
	if src.resident != 0 || len(src.pending) != 0 || src.spill == nil {
		t.Fatal("неверное состояние буфера")
	}
}

// TestStreamZIP проверяет оба пути записи ZIP и обработку ошибки в конце потока.
func TestStreamZIP(t *testing.T) {
	data := bytes.Repeat([]byte("Zyl"), 200000)
	var out bytes.Buffer
	late := errors.New("неверная контрольная сумма потока")
	for _, end := range []error{nil, late} {
		out.Reset()
		err := streamToZIP(&out, func(emit func(sevenMember) error) error {
			for _, m := range []sevenMember{streamFixture("папка/текст", data), streamFixture("пусто", nil)} {
				if err := emit(m); err != nil {
					return err
				}
			}
			return end
		}, 1, 2)
		if !errors.Is(err, end) {
			t.Fatal(err)
		}
		if end != nil {
			continue
		}
		z, err := zip.NewReader(bytes.NewReader(out.Bytes()), int64(out.Len()))
		if err != nil || len(z.File) != 2 {
			t.Fatal(err)
		}
		r, err := z.File[0].Open()
		if err != nil {
			t.Fatal(err)
		}
		contents, err := io.ReadAll(r)
		if err != nil || !bytes.Equal(contents, data) {
			t.Fatal(err)
		}
		if err = r.Close(); err != nil {
			t.Fatal(err)
		}
	}
}

// TestStreamFailure сохраняет исходное назначение при ошибке после записи данных.
func TestStreamFailure(t *testing.T) {
	dir := t.TempDir()
	dest := dir + string(os.PathSeparator) + "output.zip"
	failure := errors.New("ошибка декодирования")
	err := writeConversion(dest, func(f *os.File) error {
		if _, err := f.WriteString("partial"); err != nil {
			return err
		}
		return failure
	})
	if !errors.Is(err, failure) {
		t.Fatal(err)
	}
	entries, err := os.ReadDir(dir)
	if err != nil || len(entries) != 0 {
		t.Fatal(entries, err)
	}
}
