// Проверяет границу между допустимым концом последовательности LZ4 Frame
// и оборванным последним кадром, в том числе при отключённой контрольной сумме.
package tarstream

import (
	"bytes"
	"io"
	"testing"

	"github.com/pierrec/lz4/v4"
)

func TestLZ4FrameBoundaries(t *testing.T) {
	payload := bytes.Repeat([]byte("данные архива"), 4096)
	for _, checksum := range []bool{true, false} {
		var frame bytes.Buffer
		encoder := lz4.NewWriter(&frame)
		if err := encoder.Apply(lz4.ChecksumOption(checksum)); err != nil {
			t.Fatal(err)
		}
		if _, err := encoder.Write(payload); err != nil {
			t.Fatal(err)
		}
		if err := encoder.Close(); err != nil {
			t.Fatal(err)
		}
		read := func(data []byte) ([]byte, error) {
			r, err := decodedStream(bytes.NewReader(data), ".tar.lz4", 1)
			if err != nil {
				return nil, err
			}
			defer r.Close()
			return io.ReadAll(r)
		}
		var sequence bytes.Buffer
		sequence.Write(frame.Bytes())
		sequence.Write([]byte{0x50, 0x2a, 0x4d, 0x18, 1, 0, 0, 0, 42})
		sequence.Write(frame.Bytes())
		got, err := read(sequence.Bytes())
		if err != nil || !bytes.Equal(got, bytes.Repeat(payload, 2)) {
			t.Fatalf("последовательность кадров: %v", err)
		}
		for _, cut := range []int{1, 4, 8} {
			if _, err := read(frame.Bytes()[:frame.Len()-cut]); err == nil {
				t.Fatalf("пропущен обрыв на %d байт, checksum=%t", cut, checksum)
			}
		}
	}
}
