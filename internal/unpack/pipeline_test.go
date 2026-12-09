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

func (shortWriter) Write(data []byte) (int, error) { return len(data) - 1, nil }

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
