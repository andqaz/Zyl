// Подготовка отдельных записей ZIP для последовательной записи общего каталога.
package fastzip

import (
	"archive/zip"
	"bytes"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"sync"

	"github.com/klauspost/compress/flate"
)

type entry struct {
	path   string
	header zip.FileHeader
}
type result struct {
	header zip.FileHeader
	data   []byte
	err    error
}

var pools = map[int]*sync.Pool{1: newPool(1), 5: newPool(5), 9: newPool(9)}

func newPool(level int) *sync.Pool {
	return &sync.Pool{New: func() any {
		w, err := flate.NewWriter(io.Discard, level)
		if err != nil {
			panic(err)
		}
		return w
	}}
}

// prepare сжимает одну небольшую запись и рассчитывает её контрольную сумму.
func prepare(e entry, encoders *sync.Pool, counter *packCounter, cache *contentCache, level int) (r result) {
	r.header = e.header
	if e.header.FileInfo().IsDir() {
		return
	}
	f, err := os.Open(e.path)
	if err != nil {
		r.err = err
		return
	}
	defer f.Close()
	h := &r.header
	h.Method = zip.Deflate
	reader := io.LimitReader(counter.reader(f), int64(h.UncompressedSize64)+1)
	if nativeAvailable() && h.UncompressedSize64 >= 64 {
		var input bytes.Buffer
		input.Grow(int(h.UncompressedSize64) + 1)
		_, err := input.ReadFrom(reader)
		data := input.Bytes()
		if err != nil {
			r.err = err
			return
		}
		if uint64(len(data)) != h.UncompressedSize64 {
			r.err = fmt.Errorf("размер файла изменился: %s", e.path)
			return
		}
		if encoded := cache.encode(data, level, false); encoded != nil {
			r.data = encoded
			h.CRC32 = crc32.ChecksumIEEE(data)
			h.CompressedSize64 = uint64(len(encoded))
			return
		}
		reader = bytes.NewReader(data)
	}
	var out bytes.Buffer
	crc := crc32.NewIEEE()
	w := encoders.Get().(*flate.Writer)
	defer encoders.Put(w)
	w.Reset(&out)
	n, err := io.Copy(io.MultiWriter(w, crc), reader)
	if err == nil {
		err = w.Close()
	}
	if err != nil {
		r.err = err
		return
	}
	if uint64(n) != h.UncompressedSize64 {
		r.err = fmt.Errorf("размер файла изменился: %s", e.path)
		return
	}
	h.CRC32 = crc.Sum32()
	r.data = out.Bytes()
	h.CompressedSize64 = uint64(len(r.data))
	return
}
