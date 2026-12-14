// Готовит короткие ZIP-записи из уже прочитанного буфера, проверяет размер
// и выбирает Store, когда Deflate не уменьшает содержимое.
package fastzip

import (
	"archive/zip"
	"bytes"
	"fmt"
	"github.com/klauspost/compress/flate"
	"hash/crc32"
	"io"
	"sync"
)

func finishTiny(e entry, data []byte, err error, encoders *sync.Pool, counter *packCounter) result {
	r := result{header: e.header, data: data}
	if err != nil && err != io.EOF {
		r.err = err
		return r
	}
	if uint64(len(data)) != e.header.UncompressedSize64 {
		r.err = fmt.Errorf("размер файла изменился: %s", e.path)
		return r
	}
	counter.advance(int64(len(data)))
	r.header.Method = zip.Store
	r.header.CRC32 = crc32.ChecksumIEEE(data)
	if len(data) == 0 {
		// Пустой финальный блок Deflate с фиксированным кодом конца потока.
		r.header.Method = zip.Deflate
		r.data = []byte{0x03, 0x00}
	} else if mayCompressTiny(data) {
		var out bytes.Buffer
		w := encoders.Get().(*flate.Writer)
		defer encoders.Put(w)
		w.Reset(&out)
		if _, r.err = w.Write(data); r.err != nil {
			return r
		}
		if r.err = w.Close(); r.err != nil {
			return r
		}
		if out.Len() < len(data) {
			r.data = out.Bytes()
			r.header.Method = zip.Deflate
		}
	}
	r.header.CompressedSize64 = uint64(len(r.data))
	return r
}

func mayCompressTiny(data []byte) bool {
	// Для ссылки LZ77 нужны хотя бы три повторных байта. На столь коротком
	// входе с почти уникальными байтами заголовок Deflate только занимает место.
	var seen [4]uint64
	repeats := 0
	for _, b := range data {
		word := &seen[b>>6]
		mask := uint64(1) << (b & 63)
		if *word&mask != 0 {
			repeats++
			if repeats == 3 {
				return true
			}
		}
		*word |= mask
	}
	return false
}
