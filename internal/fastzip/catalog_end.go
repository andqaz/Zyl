// Разделяет служебные записи порций archive/zip и формирует единое
// окончание ZIP или ZIP64. Работает только с собственными ZIP без комментария.
package fastzip

import (
	"encoding/binary"
	"errors"
	"math"
)

const (
	endSignature     = 0x06054b50
	end64Signature   = 0x06064b50
	locatorSignature = 0x07064b50
	endLength        = 22
	end64Length      = 56
	locatorLength    = 20
)

// splitCatalog проверяет реальные границы каталога по концевой записи,
// чтобы сигнатуры внутри имени или потока Deflate не влияли на разбор.
func splitCatalog(tail []byte, base uint64) ([]byte, []byte, bool, error) {
	le := binary.LittleEndian
	invalid := errors.New("неверные границы каталога ZIP")
	end := len(tail) - endLength
	if end < 0 || le.Uint32(tail[end:]) != endSignature {
		return nil, nil, false, invalid
	}
	offset := uint64(le.Uint32(tail[end+16:]))
	size := uint64(le.Uint32(tail[end+12:]))
	// Порция содержит меньше 65535 записей и меньше 4 ГиБ метаданных.
	// Хорошо сжатый файл свыше 4 ГиБ требует ZIP64 даже при малом смещении.
	wide := offset == math.MaxUint32 || offset+size != base+uint64(end)
	if wide {
		end -= end64Length + locatorLength
		if end < 0 || le.Uint32(tail[end:]) != end64Signature || le.Uint32(tail[end+end64Length:]) != locatorSignature {
			return nil, nil, false, invalid
		}
		offset = le.Uint64(tail[end+48:])
		size = le.Uint64(tail[end+40:])
	}
	if size > uint64(end) || offset != base+uint64(end)-size {
		return nil, nil, false, invalid
	}
	start := end - int(size)
	return tail[:start], tail[start:end], wide, nil
}

// catalogEnd сохраняет те же пороги ZIP64 и поля совместимости, что archive/zip.
func catalogEnd(count, size, offset uint64, wide bool) []byte {
	le := binary.LittleEndian
	var buf [end64Length + locatorLength + endLength]byte
	pos := 0
	if wide || count >= math.MaxUint16 || size >= math.MaxUint32 || offset >= math.MaxUint32 {
		le.PutUint32(buf[:], end64Signature)
		le.PutUint64(buf[4:], end64Length-12)
		le.PutUint16(buf[12:], 45)
		le.PutUint16(buf[14:], 45)
		le.PutUint64(buf[24:], count)
		le.PutUint64(buf[32:], count)
		le.PutUint64(buf[40:], size)
		le.PutUint64(buf[48:], offset)
		loc := buf[end64Length:]
		le.PutUint32(loc, locatorSignature)
		le.PutUint64(loc[8:], offset+size)
		le.PutUint32(loc[16:], 1)
		pos = end64Length + locatorLength
	}
	e := buf[pos:]
	le.PutUint32(e, endSignature)
	le.PutUint16(e[8:], uint16(min(count, math.MaxUint16)))
	le.PutUint16(e[10:], uint16(min(count, math.MaxUint16)))
	le.PutUint32(e[12:], uint32(min(size, math.MaxUint32)))
	le.PutUint32(e[16:], uint32(min(offset, math.MaxUint32)))
	return buf[:pos+endLength]
}
