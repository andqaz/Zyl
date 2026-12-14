// Разбирает относительные символические ссылки NTFS в контейнере 7z.
// Возвращает переносимую цель для общей проверки перед созданием ссылки.
package unpack

import (
	"encoding/binary"
	"fmt"
	"strings"
	"unicode/utf16"
)

func reparseTarget(data []byte) (string, error) {
	const relativeSymlinkTag = 0xa000000c
	if len(data) < 20 || binary.LittleEndian.Uint32(data) != relativeSymlinkTag ||
		int(binary.LittleEndian.Uint16(data[4:])) != len(data)-8 || binary.LittleEndian.Uint32(data[16:]) != 1 {
		return "", fmt.Errorf("unsupported reparse point")
	}
	offset := int(binary.LittleEndian.Uint16(data[8:]))
	length := int(binary.LittleEndian.Uint16(data[10:]))
	if offset%2 != 0 || length%2 != 0 || offset+length > len(data)-20 {
		return "", fmt.Errorf("invalid reparse target length")
	}
	units := make([]uint16, length/2)
	for i := range units {
		units[i] = binary.LittleEndian.Uint16(data[20+offset+i*2:])
	}
	return strings.ReplaceAll(string(utf16.Decode(units)), `\`, "/"), nil
}
