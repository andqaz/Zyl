// Определяет общую резервную кодировку по именам центрального каталога ZIP.
// Unicode-метаданные отдельных записей всегда имеют приоритет. Содержимое файлов не читается.
package zipname

import (
	"archive/zip"
	"bytes"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/saintfish/chardet"
)

// Detect возвращает номер кодовой страницы для немаркированных имён.
// При недостатке данных ноль сохраняет обычное поведение системного декодера.
func Detect(files []*zip.File) uint {
	const limit = 8192
	sample := make([]byte, 0)
	seen := map[string]bool{}
	validUTF8 := true
	for _, f := range files {
		if f.Flags&(1<<11) != 0 || isASCII(f.Name) {
			continue
		}
		if _, ok := unicodeExtra(&f.FileHeader, f.Name, 0x7075); ok {
			continue
		}
		validUTF8 = validUTF8 && utf8.ValidString(f.Name)
		if len(sample) >= limit {
			continue
		}
		for _, part := range strings.FieldsFunc(f.Name, func(r rune) bool { return r == '/' || r == '.' || r == '_' || r == ' ' }) {
			if isASCII(part) || seen[part] {
				continue
			}
			seen[part] = true
			sample = append(sample, ' ')
			sample = append(sample, part[:min(len(part), limit-len(sample))]...)
			if len(sample) >= limit {
				break
			}
		}
	}
	if len(sample) == 0 {
		return 0
	}
	if validUTF8 {
		return 65001
	}
	return estimate(sample)
}

// DetectionLabel описывает источник имён для просмотрщика. Пустая строка означает,
// что для старых байтов надёжную кодировку определить не удалось.
func DetectionLabel(files []*zip.File, page uint) string {
	if page == 65001 {
		return "UTF-8"
	}
	if page != 0 {
		return "CP" + strconv.FormatUint(uint64(page), 10)
	}
	label := "ASCII"
	for _, f := range files {
		if f.Flags&(1<<11) != 0 {
			label = "UTF-8"
			continue
		}
		if _, ok := unicodeExtra(&f.FileHeader, f.Name, 0x7075); ok {
			label = "UTF-8"
		} else if !isASCII(f.Name) {
			return ""
		}
	}
	return label
}

func isASCII(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] >= utf8.RuneSelf {
			return false
		}
	}
	return true
}

var detectedPages = map[string]uint{"windows-1251": 1251, "windows-1256": 1256,
	"Shift_JIS": 932, "GB-18030": 936, "EUC-KR": 949, "Big5": 950, "windows-1252": 1252,
	"ISO-8859-1": 1252, "ISO-8859-9": 1254, "ISO-8859-7": 1253, "ISO-8859-8-I": 1255,
	"KOI8-R": 20866, "ISO-8859-5": 28595, "ISO-8859-2": 28592}

func estimate(sample []byte) uint {
	detector := chardet.NewTextDetector()
	var best uint
	score := 9
	consider := func(cp uint, confidence int) {
		if cp == 0 {
			return
		}
		decoded, _ := codePages[cp].NewDecoder().String(string(sample))
		if strings.ContainsRune(decoded, utf8.RuneError) {
			return
		}
		prevLower := false
		lastScript := 0
		signs, nonASCII := 0, 0
		for _, r := range decoded {
			script := 0
			if unicode.Is(unicode.Latin, r) {
				script = 1
			} else if unicode.Is(unicode.Cyrillic, r) {
				script = 2
			}
			if lastScript != 0 && script != 0 && lastScript != script {
				confidence -= 9
			}
			lastScript = script
			if r > 127 {
				nonASCII++
				if !unicode.IsLetter(r) {
					signs++
				}
			}
			if unicode.IsControl(r) || r == '\u00ad' {
				return
			}
			if r > 127 && (!unicode.IsLetter(r) || (unicode.IsUpper(r) && prevLower)) {
				confidence -= 12
			}
			prevLower = unicode.IsLower(r)
		}
		if signs > 0 && signs*2 >= nonASCII {
			return
		}
		if confidence > score || confidence == score && best != 0 && cp < best {
			best, score = cp, confidence
		}
	}
	// На коротких именах у триграмм часто недостаточно контекста. Проверяем,
	// образуют ли старшие байты слово с русскими гласными и согласными.
	for _, cp := range []uint{1251, 866, 20866} {
		decoded, _ := codePages[cp].NewDecoder().String(string(sample))
		letters, vowels, other, upper := 0, 0, 0, 0
		for _, r := range decoded {
			if r < 128 {
				continue
			}
			lower := unicode.ToLower(r)
			if !(lower >= 'а' && lower <= 'я' || lower == 'ё') {
				other++
				continue
			}
			letters++
			if unicode.IsUpper(r) {
				upper++
			}
			if strings.ContainsRune("аеёиоуыэюя", lower) {
				vowels++
			}
		}
		if letters >= 3 && other == 0 && vowels > 0 && vowels < letters && upper <= letters/2 {
			consider(cp, 20+min(letters, 12))
		}
	}
	results, _ := detector.DetectAll(sample)
	for _, r := range results {
		consider(detectedPages[r.Charset], r.Confidence)
	}
	// У моделей ICU нет DOS-таблиц. Проверяем ту же последовательность букв
	// в кодировке языковой модели, только если преобразование обратимо.
	for _, pair := range [][2]uint{{866, 1251}, {850, 1252}, {437, 1252}} {
		decoded, _ := codePages[pair[0]].NewDecoder().Bytes(sample)
		recoded, err := codePages[pair[1]].NewEncoder().Bytes(decoded)
		if err != nil || bytes.Equal(sample, recoded) {
			continue
		}
		results, _ := detector.DetectAll(recoded)
		for _, r := range results {
			if detectedPages[r.Charset] == pair[1] {
				consider(pair[0], r.Confidence)
			}
		}
	}
	return best
}

// DetectFile используется только при переходе к внешнему декодеру, которому нужен числовой ключ -mcp.
func DetectFile(path string) (uint, error) {
	z, err := zip.OpenReader(path)
	if err != nil {
		return 0, err
	}
	defer z.Close()
	return Detect(z.File), nil
}
