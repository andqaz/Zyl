// Проверяет ограниченную очередь чтения ZIP, передачу частичных блоков
// и завершение читателя при отказе записи или обрыве источника.
package fastzip

import (
	"bytes"
	"errors"
	"io"
	"testing"
	"testing/iotest"
)

type failingStreamWriter struct{ err error }

func (w failingStreamWriter) Write(data []byte) (int, error) { return len(data) / 2, w.err }

// TestReadAhead проверяет возврат всех буферов, включая блоки в полёте.
func TestReadAhead(t *testing.T) {
	data := bytes.Repeat([]byte("archive"), blockSize)
	failure := errors.New("ошибка записи")
	for _, depth := range []int{1, 2} {
		buffers := newReadBuffers(depth)
		for _, test := range []struct {
			dst  io.Writer
			src  io.Reader
			want int64
			err  error
		}{
			{failingStreamWriter{failure}, bytes.NewReader(data), blockSize / 2, failure},
			{failingStreamWriter{}, bytes.NewReader(data), blockSize / 2, io.ErrShortWrite},
			{io.Discard, io.MultiReader(bytes.NewReader(data[:31]), iotest.ErrReader(io.ErrUnexpectedEOF)), 31, io.ErrUnexpectedEOF},
			{io.Discard, bytes.NewReader(nil), 0, nil},
		} {
			n, err := buffers.copyAhead(test.dst, test.src)
			if n != test.want || !errors.Is(err, test.err) || len(buffers) != cap(buffers) {
				t.Fatalf("глубина %d, результат %d, ошибка %v, буферов %d", depth, n, err, len(buffers))
			}
		}
		var got bytes.Buffer
		src := data[:2*blockSize+37]
		n, err := buffers.copyAhead(&got, iotest.DataErrReader(bytes.NewReader(src)))
		if err != nil || n != int64(len(src)) || !bytes.Equal(got.Bytes(), src) || len(buffers) != cap(buffers) {
			t.Fatalf("повторное чтение %d, %v", n, err)
		}
	}
}
