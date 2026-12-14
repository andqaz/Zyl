// Компактное чтение большого каталога ZIP64 только для просмотра.
// При нестандартной разметке, старой кодировке или ошибке весь каталог
// заново проверяет archive/zip. Этот путь не используется для извлечения.
package main

import (
	"archive/zip"
	"bufio"
	"encoding/binary"
	"io"
	"path/filepath"
	"strings"
	"unicode/utf8"
	"zyl/internal/zipname"
)

const (
	zip64TailSize     = 56 + 20 + 22 // ZIP64 EOCD, указатель и обычный EOCD без комментария
	zipHeaderSize     = 46
	maxCompactEntries = 1 << 20
)

func compactZIPCatalog(f io.ReaderAt, size int64) []memberInfo {
	if size < 65535*zipHeaderSize+zip64TailSize {
		return nil
	}
	var tail [zip64TailSize]byte
	end := size - zip64TailSize
	if _, err := f.ReadAt(tail[:], end); err != nil {
		return nil
	}
	return readCompactZIP(f, tail[:], uint64(end))
}

// Принимаем только однодисковый ZIP64 со стандартным окончанием.
// Границы и число записей проверяются до выделения памяти под список.
func readCompactZIP(f io.ReaderAt, tail []byte, end uint64) []memberInfo {
	le := binary.LittleEndian
	if len(tail) != zip64TailSize || le.Uint32(tail) != 0x06064b50 || le.Uint64(tail[4:]) != 44 ||
		le.Uint64(tail[16:]) != 0 || le.Uint32(tail[56:]) != 0x07064b50 ||
		le.Uint32(tail[60:]) != 0 || le.Uint64(tail[64:]) != end || le.Uint32(tail[72:]) != 1 ||
		le.Uint32(tail[76:]) != 0x06054b50 || le.Uint32(tail[80:]) != 0 ||
		le.Uint32(tail[84:]) != 0xffffffff || le.Uint16(tail[96:]) != 0 {
		return nil
	}
	count, size, start := le.Uint64(tail[32:]), le.Uint64(tail[40:]), le.Uint64(tail[48:])
	if count < 65535 || count > maxCompactEntries || count != le.Uint64(tail[24:]) ||
		start > end || size != end-start || count > size/zipHeaderSize ||
		uint64(le.Uint32(tail[88:])) != min(size, 0xffffffff) ||
		uint64(le.Uint32(tail[92:])) != min(start, 0xffffffff) {
		return nil
	}
	r := bufio.NewReaderSize(io.NewSectionReader(f, int64(start), int64(size)), 128<<10)
	entries := make([]memberInfo, count)
	label := "ASCII"
	for i := range entries {
		h, err := r.Peek(zipHeaderSize)
		if err != nil || le.Uint32(h) != 0x02014b50 || le.Uint16(h[34:]) != 0 ||
			le.Uint32(h[20:]) == 0xffffffff || le.Uint32(h[24:]) == 0xffffffff ||
			le.Uint32(h[42:]) == 0xffffffff || uint64(le.Uint32(h[42:])) >= start {
			return nil
		}
		n, extra, comment := int(le.Uint16(h[28:])), int(le.Uint16(h[30:])), int(le.Uint16(h[32:]))
		header := zip.FileHeader{CreatorVersion: le.Uint16(h[4:]), Flags: le.Uint16(h[8:]), ExternalAttrs: le.Uint32(h[38:])}
		length := uint64(le.Uint32(h[24:]))
		recordSize := zipHeaderSize + n + extra + comment
		record, err := r.Peek(recordSize)
		if err != nil || n == 0 {
			return nil
		}
		name := record[zipHeaderSize : zipHeaderSize+n]
		header.Name = string(name)
		header.Extra = record[zipHeaderSize+n : zipHeaderSize+n+extra]
		pathField, ok := compactZIPFields(header.Extra)
		if !ok {
			return nil
		}
		directory := header.Mode().IsDir()
		if !filepath.IsLocal(header.Name) || strings.ContainsAny(header.Name, "\\\x00") {
			return nil
		}
		if header.Flags&(1<<11) != 0 {
			if !utf8.Valid(name) {
				return nil
			}
			label = "UTF-8"
		} else if pathField {
			decoded, valid := zipname.UnicodePath(&header)
			if !valid || !filepath.IsLocal(decoded) || strings.ContainsAny(decoded, "\\\x00") {
				return nil
			}
			header.Name = decoded
			label = "UTF-8"
		} else {
			for _, c := range name {
				if c >= utf8.RuneSelf {
					return nil
				}
			}
		}
		var day uint32
		if dos := le.Uint16(h[14:]); dos != 0 {
			day = uint32(1980+dos>>9)*10000 + uint32((dos>>5)&15)*100 + uint32(dos&31)
		}
		entries[i] = memberInfo{modifiedDay: day, Name: header.Name, Size: length, Directory: directory, Encrypted: header.Flags&1 != 0}
		if _, err := r.Discard(recordSize); err != nil {
			return nil
		}
		size -= uint64(recordSize)
	}
	if size != 0 {
		return nil
	}
	entries[0].AutoEncoding = label
	return entries
}

// Разрешаем только поля времени и Unicode Path. Прочие поля, включая
// расширенные размеры ZIP64, разбирает стандартный читатель.
func compactZIPFields(extra []byte) (pathField, ok bool) {
	for len(extra) >= 4 {
		id, n := binary.LittleEndian.Uint16(extra), int(binary.LittleEndian.Uint16(extra[2:]))
		if (id != 0x000a && id != 0x5455 && id != 0x7075) || n > len(extra)-4 {
			return false, false
		}
		pathField = pathField || id == 0x7075
		extra = extra[4+n:]
	}
	return pathField, len(extra) == 0
}
