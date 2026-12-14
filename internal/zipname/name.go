// Package zipname читает текст центрального каталога ZIP. Все операции используют
// одно отображение имени, сохраняя исходный заголовок для переноса сжатых записей.
package zipname

import (
	"archive/zip"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"unicode/utf8"
)

// Name возвращает имя в Unicode. Перед публикацией на диск вызывающий код проверяет путь.
func Name(h *zip.FileHeader) (string, error) { return decode(h, h.Name, 0x7075, 0) }

// Comment читает комментарий для новой версии записи, заголовок которой будет записан в UTF-8.
func Comment(h *zip.FileHeader) (string, error) { return decode(h, h.Comment, 0x6375, 0) }

func decode(h *zip.FileHeader, raw string, field uint16, cp uint) (string, error) {
	if h.Flags&(1<<11) != 0 {
		if !utf8.ValidString(raw) {
			return "", fmt.Errorf("ZIP: неверный текст UTF-8 в поле %04x", field)
		}
		return raw, nil
	}
	if s, ok := unicodeExtra(h, raw, field); ok {
		return s, nil
	}
	if cp != 0 {
		return codePages[cp].NewDecoder().String(raw)
	}
	if utf8.ValidString(raw) {
		return raw, nil
	}
	return legacy(raw, byte(h.CreatorVersion>>8))
}

// UnicodePath возвращает имя из поля Info-ZIP только при совпадении CRC и корректном UTF-8.
func UnicodePath(h *zip.FileHeader) (string, bool) {
	return unicodeExtra(h, h.Name, 0x7075)
}

func unicodeExtra(h *zip.FileHeader, raw string, field uint16) (string, bool) {
	for extra := h.Extra; len(extra) >= 4; {
		id := binary.LittleEndian.Uint16(extra)
		size := int(binary.LittleEndian.Uint16(extra[2:]))
		if size > len(extra)-4 {
			break
		}
		data := extra[4 : 4+size]
		extra = extra[4+size:]
		// CRC относится к исходным байтам имени: после переименования старое дополнение недействительно.
		if id == field && len(data) > 5 && data[0] == 1 && binary.LittleEndian.Uint32(data[1:]) == crc32.ChecksumIEEE([]byte(raw)) && utf8.Valid(data[5:]) {
			return string(data[5:]), true
		}
	}
	return "", false
}
