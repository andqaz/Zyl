// Явный выбор кодировки относится только к старым именам без Unicode-метаданных.
// Таблицы совпадают с вариантами в меню просмотрщика на всех платформах.
package zipname

import (
	"archive/zip"
	"fmt"
	"golang.org/x/text/encoding"
	"golang.org/x/text/encoding/charmap"
	"golang.org/x/text/encoding/japanese"
	"golang.org/x/text/encoding/korean"
	"golang.org/x/text/encoding/simplifiedchinese"
	"golang.org/x/text/encoding/traditionalchinese"
	"golang.org/x/text/encoding/unicode"
)

var codePages = map[uint]encoding.Encoding{
	20866: charmap.KOI8R, 28592: charmap.ISO8859_2, 28595: charmap.ISO8859_5, 437: charmap.CodePage437, 850: charmap.CodePage850, 866: charmap.CodePage866,
	1250: charmap.Windows1250, 1251: charmap.Windows1251, 1252: charmap.Windows1252,
	1253: charmap.Windows1253, 1254: charmap.Windows1254, 1255: charmap.Windows1255, 1256: charmap.Windows1256,
	932: japanese.ShiftJIS, 936: simplifiedchinese.GBK, 949: korean.EUCKR, 950: traditionalchinese.Big5, 65001: unicode.UTF8,
}

// Supported сообщает, может ли встроенный декодер использовать эту кодовую страницу.
func Supported(cp uint) bool { return cp == 0 || codePages[cp] != nil }

// NameWithCodePage читает имя с заданной резервной кодировкой. Ноль выбирает автоматический режим.
func NameWithCodePage(h *zip.FileHeader, cp uint) (string, error) {
	if cp != 0 && codePages[cp] == nil {
		return "", fmt.Errorf("ZIP: неизвестная кодовая страница %d", cp)
	}
	return decode(h, h.Name, 0x7075, cp)
}
