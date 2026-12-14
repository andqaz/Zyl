// Чтение локальных заголовков ZIP без центрального каталога. Сканер пропускает
// повреждённые участки и ищет следующую запись блоками с перекрытием.
package ziprepair

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
)

var little = binary.LittleEndian
var local = []byte{'P', 'K', 3, 4}
var descriptor = []byte{'P', 'K', 7, 8}

const (
	localSize = 30
	max32     = 1<<32 - 1
)

type scanner struct {
	file    *os.File
	size    int64
	block   []byte
	start   int64
	valid   int
	readErr error
}

// ReadAt запоминает сбой носителя отдельно от обрыва ZIP. При ошибке
// ввода-вывода команда не должна публиковать неполную копию как успешную.
func (s *scanner) ReadAt(p []byte, off int64) (int, error) {
	n, err := s.file.ReadAt(p, off)
	if err != nil && err != io.EOF && s.readErr == nil {
		s.readErr = err
	}
	return n, err
}

func (s *scanner) find(pos int64, signature []byte) int64 {
	for pos <= s.size-int64(len(signature)) {
		if pos < s.start || pos+int64(len(signature)) > s.start+int64(s.valid) {
			s.start = pos
			s.valid, _ = s.ReadAt(s.block, pos)
			if s.valid < len(signature) {
				break
			}
		}
		if i := bytes.Index(s.block[pos-s.start:s.valid], signature); i >= 0 {
			return pos + int64(i)
		}
		pos = s.start + int64(s.valid-len(signature)+1)
	}
	return -1
}

type record struct {
	header           zip.FileHeader
	data             int64
	descriptor, wide bool
}

func (s *scanner) header(off int64) (record, bool) {
	var b [localSize]byte
	if _, err := s.ReadAt(b[:], off); err != nil {
		return record{}, false
	}
	nameLen := int(little.Uint16(b[26:]))
	extraLen := int(little.Uint16(b[28:]))
	data := off + localSize + int64(nameLen+extraLen)
	if nameLen == 0 || data > s.size {
		return record{}, false
	}
	meta := make([]byte, nameLen+extraLen)
	if _, err := s.ReadAt(meta, off+localSize); err != nil {
		return record{}, false
	}
	flags := little.Uint16(b[6:])
	h := zip.FileHeader{Name: string(meta[:nameLen]), Method: little.Uint16(b[8:]), Flags: flags & 0x800,
		ReaderVersion: 20, CreatorVersion: 20, ModifiedTime: little.Uint16(b[10:]), ModifiedDate: little.Uint16(b[12:]),
		CRC32: little.Uint32(b[14:]), CompressedSize64: uint64(little.Uint32(b[18:])), UncompressedSize64: uint64(little.Uint32(b[22:]))}
	wide := h.UncompressedSize64 == max32 || h.CompressedSize64 == max32
	if wide {
		h.ReaderVersion = 45
		extra := meta[nameLen:]
		for len(extra) >= 4 {
			tag, n := little.Uint16(extra), int(little.Uint16(extra[2:]))
			extra = extra[4:]
			if n > len(extra) {
				return record{}, false
			}
			if tag == 1 {
				field := extra[:n]
				for _, v := range []*uint64{&h.UncompressedSize64, &h.CompressedSize64} {
					if *v == max32 {
						if len(field) < 8 {
							return record{}, false
						}
						*v = little.Uint64(field)
						field = field[8:]
					}
				}
				break
			}
			extra = extra[n:]
		}
	}
	r := record{header: h, data: data, descriptor: flags&8 != 0, wide: wide}
	name := strings.TrimSuffix(h.Name, "/")
	// Сохраняем только обычные файлы и каталоги с переносимыми путями.
	safe := name != "." && fs.ValidPath(name) && filepath.IsLocal(name) && !strings.ContainsAny(name, "\\:\x00")
	return r, safe && flags&0x2041 == 0 && (h.Method == zip.Deflate || h.Method == zip.Store)
}

func (s *scanner) section(off int64) *io.SectionReader {
	return io.NewSectionReader(s, off, s.size-off)
}
