// Проверка границ параллельных блоков и побайтовой стабильности Deflate при изменении числа работников.
package fastzip

import (
	"bytes"
	"compress/flate"
	"io"
	"math/rand"
	"testing"
)

func TestBlockBoundaries(t *testing.T) {
	data := make([]byte, 2*blockSize+13)
	rand.New(rand.NewSource(31)).Read(data[:blockSize])
	for _, n := range []int{0, blockSize - 1, blockSize, blockSize + 1, len(data)} {
		var reference []byte
		for _, workers := range []int{1, 8} {
			var out bytes.Buffer
			w := &blockWriter{output: &out, workers: workers}
			if _, err := w.Write(data[:n/2]); err != nil {
				t.Fatal(err)
			}
			if _, err := w.Write(data[n/2 : n]); err != nil {
				t.Fatal(err)
			}
			if err := w.Close(); err != nil {
				t.Fatal(err)
			}
			if reference != nil && !bytes.Equal(reference, out.Bytes()) {
				t.Fatalf("результат зависит от распараллеливания при размере %d", n)
			}
			reference = out.Bytes()
			reader := flate.NewReader(bytes.NewReader(reference))
			restored, err := io.ReadAll(reader)
			reader.Close()
			if err != nil || !bytes.Equal(restored, data[:n]) {
				t.Fatalf("ошибка на границе %d: %v", n, err)
			}
		}
	}
}
