// Проверяет размер и CRC-32 распакованных данных. Граница Deflate определяется
// по концу потока, даже если заголовок не содержит длины записи.
package ziprepair

import (
	"archive/zip"
	"bufio"
	"bytes"
	"compress/flate"
	"hash/crc32"
	"io"
)

func (s *scanner) checkDescriptor(at int64, wide bool, crc uint32, compressed, plain uint64) int64 {
	var b [24]byte
	n, _ := s.ReadAt(b[:], at)
	for _, skip := range []int{0, 4} {
		if skip == 4 && !bytes.Equal(b[:4], descriptor) {
			continue
		}
		data := b[skip:]
		if little.Uint32(data) != crc {
			continue
		}
		if wide && n >= skip+20 && little.Uint64(data[4:]) == compressed && little.Uint64(data[12:]) == plain {
			return at + int64(skip+20)
		}
		if !wide && n >= skip+12 && uint64(little.Uint32(data[4:])) == compressed && uint64(little.Uint32(data[8:])) == plain {
			return at + int64(skip+12)
		}
	}
	return -1
}

// У Store нет маркера конца потока. Проверяем кандидатов последовательно,
// не пересчитывая предыдущие байты при ложном совпадении сигнатуры.
func (s *scanner) stored(r *record) int64 {
	hash := crc32.NewIEEE()
	pos := r.data
	for {
		at := s.find(pos, descriptor)
		if at < 0 {
			return -1
		}
		if _, err := io.CopyN(hash, s.section(pos), at-pos); err != nil {
			return -1
		}
		size := uint64(at - r.data)
		if end := s.checkDescriptor(at, r.wide, hash.Sum32(), size, size); end >= 0 {
			r.header.CRC32 = hash.Sum32()
			r.header.CompressedSize64 = size
			r.header.UncompressedSize64 = size
			return end
		}
		hash.Write(descriptor[:1])
		pos = at + 1
	}
}

func (s *scanner) verify(r *record) int64 {
	h := &r.header
	if r.descriptor && h.Method == zip.Store {
		return s.stored(r)
	}
	if !r.descriptor && h.CompressedSize64 > uint64(s.size-r.data) {
		return -1
	}
	section := s.section(r.data)
	var input io.Reader = section
	if !r.descriptor {
		input = io.LimitReader(section, int64(h.CompressedSize64))
	}
	buffered := bufio.NewReaderSize(input, 32<<10)
	input = buffered
	if h.Method == zip.Deflate {
		dec := flate.NewReader(buffered)
		defer dec.Close()
		input = dec
	}
	hash := crc32.NewIEEE()
	n, err := io.Copy(hash, input)
	if err != nil {
		return -1
	}
	consumed, _ := section.Seek(0, io.SeekCurrent)
	compressed := consumed - int64(buffered.Buffered())
	end := r.data + compressed
	if r.descriptor {
		h.CRC32 = hash.Sum32()
		h.CompressedSize64 = uint64(compressed)
		h.UncompressedSize64 = uint64(n)
		return s.checkDescriptor(end, r.wide, h.CRC32, uint64(compressed), uint64(n))
	}
	if h.CRC32 != hash.Sum32() || h.UncompressedSize64 != uint64(n) || h.CompressedSize64 != uint64(compressed) {
		return -1
	}
	return end
}
