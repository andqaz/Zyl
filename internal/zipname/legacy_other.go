//go:build !windows

// Для старого ZIP без сведений о кодировке используем исходную таблицу IBM PC.
package zipname

import "golang.org/x/text/encoding/charmap"

func legacy(raw string, _ byte) (string, error) {
	return charmap.CodePage437.NewDecoder().String(raw)
}
