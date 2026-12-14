// Проверяет передачу ошибок между декодером ZIP и писателем больших файлов.
// Особенно важна ошибка целостности на точной границе выходного блока.
package unpack

import (
	"archive/zip"
	"bytes"
	"errors"
	"io"
	"testing"
	"testing/iotest"
)

type shortWriter struct{}

// BenchmarkSmallEntry измеряет перенос данных без затрат на создание файла.
// Скрываем WriterTo и ReaderFrom, как у потокового ZIP с выводом прогресса.
func BenchmarkSmallEntry(b *testing.B) {
	data := make([]byte, 8<<10)
	src := bytes.NewReader(data)
	in := struct{ io.Reader }{src}
	out := struct{ io.Writer }{io.Discard}
	b.ReportAllocs()
	for b.Loop() {
		src.Reset(data)
		n, err := copyEntry(out, in, uint64(len(data)))
		if err != nil || n != int64(len(data)) {
			b.Fatalf("записано %d, ошибка %v", n, err)
		}
	}
}

func (shortWriter) Write(data []byte) (int, error) { return len(data) - 1, nil }

// TestSmallEntryErrors проверяет передачу ошибок потокового чтения и записи.
func TestSmallEntryErrors(t *testing.T) {
	data := bytes.Repeat([]byte{42}, 32<<10)
	src := io.MultiReader(bytes.NewReader(data), iotest.ErrReader(zip.ErrChecksum))
	n, err := copyEntry(io.Discard, struct{ io.Reader }{src}, uint64(len(data)))
	if !errors.Is(err, zip.ErrChecksum) || n != int64(len(data)) {
		t.Fatalf("записано %d, ошибка %v", n, err)
	}
	if _, err := copyEntry(shortWriter{}, struct{ io.Reader }{bytes.NewReader(data)}, uint64(len(data))); !errors.Is(err, io.ErrShortWrite) {
		t.Fatalf("неверная ошибка записи: %v", err)
	}
}

func TestPipelineChecksLastBlock(t *testing.T) {
	payload := bytes.Repeat([]byte{23}, 2<<20)
	for _, final := range []error{io.EOF, zip.ErrChecksum} {
		src := iotest.DataErrReader(io.MultiReader(bytes.NewReader(payload), iotest.ErrReader(final)))
		var out bytes.Buffer
		n, err := pipelineCopy(&out, src)
		if final == io.EOF {
			final = nil
		}
		if !errors.Is(err, final) || n != int64(len(payload)) || !bytes.Equal(out.Bytes(), payload) {
			t.Fatalf("записано %d, ошибка %v (ожидалась %v)", n, err, final)
		}
	}
}

func TestPipelineStopsOnShortWrite(t *testing.T) {
	_, err := pipelineCopy(shortWriter{}, bytes.NewReader(make([]byte, 4<<20)))
	if !errors.Is(err, io.ErrShortWrite) {
		t.Fatalf("неверная ошибка записи: %v", err)
	}
}
