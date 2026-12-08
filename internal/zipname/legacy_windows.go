// Кодовые страницы архивов без Unicode-метаданных следуют выбору Windows-декодера 7-Zip.
package zipname

import (
	"golang.org/x/sys/windows"
	"unicode/utf16"
)

func legacy(raw string, host byte) (string, error) {
	var cp uint32 // CP_ACP для остальных систем-создателей.
	switch host {
	case 0, 3, 10:
		cp = 1 /* CP_OEMCP: FAT, Unix, NTFS */
	}
	data := []byte(raw)
	result := make([]uint16, len(data))
	n, err := windows.MultiByteToWideChar(cp, 0, &data[0], int32(len(data)), &result[0], int32(len(result)))
	if err != nil {
		return "", err
	}
	return string(utf16.Decode(result[:n])), nil
}
