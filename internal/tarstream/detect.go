// Распознавание входных архивов для каталога, просмотра и распаковки.
// Проверяет сигнатуры и ограниченный префикс сжатого потока. Для создания
// архивов остаются отдельные функции выбора формата по имени назначения.
package tarstream

import (
	"bytes"
	"io"
	"os"
	"path/filepath"
	"strings"

	"github.com/klauspost/compress/zstd"
	"github.com/ulikunitz/xz/lzma"
)

const probeLimit = 1 << 20

// Detect возвращает каноническое расширение входного файла. Если сигнатура
// неоднозначна, окончательное решение принимает декодер по подсказке имени.
func Detect(path string) string {
	hint := Format(path)
	if hint == "" {
		hint = SingleFormat(path)
	}
	if hint == "" {
		hint = strings.ToLower(filepath.Ext(path))
	}
	f, err := os.Open(path)
	if err != nil {
		return hint
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() {
		return hint
	}
	var header [512]byte
	n, _ := f.ReadAt(header[:], 0)
	b := header[:n]
	if codec := streamMagic(b); codec != "" {
		if tarPayload(f, codec, hint) {
			return ".tar" + codec
		}
		return codec
	}
	switch {
	case bytes.HasPrefix(b, []byte("PK\x03\x04")), bytes.HasPrefix(b, []byte("PK\x05\x06")), bytes.HasPrefix(b, []byte("PK\x07\x08")), bytes.HasPrefix(b, []byte("PK\x06\x06")):
		return ".zip"
	case bytes.HasPrefix(b, []byte("7z\xbc\xaf\x27\x1c")):
		return ".7z"
	case bytes.HasPrefix(b, []byte("Rar!\x1a\x07\x00")), bytes.HasPrefix(b, []byte("Rar!\x1a\x07\x01\x00")):
		return ".rar"
	case bytes.HasPrefix(b, []byte("MSCF")):
		return ".cab"
	case bytes.HasPrefix(b, []byte("MSWIM\x00\x00\x00")):
		return ".wim"
	case tarHeader(b):
		return ".tar"
	}
	if kind := diskSignature(f, info.Size(), b); kind != "" {
		return kind
	}
	return hint
}

func streamMagic(b []byte) string {
	switch {
	case bytes.HasPrefix(b, []byte("\x1f\x8b\x08")):
		return ".gz"
	case bytes.HasPrefix(b, []byte("\xfd7zXZ\x00")):
		return ".xz"
	case len(b) >= 4 && string(b[:3]) == "BZh" && b[3] >= '1' && b[3] <= '9':
		return ".bz2"
	case bytes.HasPrefix(b, []byte("\x28\xb5\x2f\xfd")):
		return ".zst"
	case bytes.HasPrefix(b, []byte("\x04\x22\x4d\x18")):
		return ".lz4"
	}
	return ""
}

// Проверяем контрольную сумму первого блока, включая старые TAR без ustar.
// Для PAX и GNU Next может запросить следующий блок, поэтому проверяем сумму напрямую.
func tarHeader(b []byte) bool {
	if len(b) < 512 || b[0] == 0 {
		return false
	}
	var sum, signed, stored int
	for i, c := range b[:512] {
		if i >= 148 && i < 156 {
			c = ' '
		}
		sum += int(c)
		signed += int(int8(c))
	}
	digits := bytes.Trim(b[148:156], " \x00")
	if len(digits) == 0 {
		return false
	}
	for _, c := range digits {
		if c < '0' || c > '7' {
			return false
		}
		stored = stored*8 + int(c-'0')
	}
	return stored == sum || stored == signed
}

func tarPayload(f *os.File, codec, hint string) bool {
	// Не запускаем внешний процесс и не разрешаем словарю из заголовка
	// расходовать произвольный объём памяти при предварительном просмотре.
	input := io.LimitReader(f, probeLimit)
	const maxDictionary = 64 << 20
	var r io.Reader
	switch codec {
	case ".xz":
		// Для первых 512 байт достаточно минимального словаря LZMA2.
		// Полный XZ-декодер выделил бы размер из недоверенного заголовка.
		var header [13]byte
		if _, err := io.ReadFull(input, header[:]); err != nil || header[12] == 0 {
			return hint == ".tar.xz"
		}
		headerSize := (int(header[12]) + 1) * 4
		if _, err := io.CopyN(io.Discard, input, int64(headerSize-1)); err != nil {
			return hint == ".tar.xz"
		}
		x, err := (lzma.Reader2Config{DictCap: 4096}).NewReader2(input)
		if err != nil {
			return hint == ".tar.xz"
		}
		r = x
	case ".zst":
		z, err := zstd.NewReader(input, zstd.WithDecoderConcurrency(1), zstd.WithDecoderMaxMemory(maxDictionary))
		if err != nil {
			return hint == ".tar"+codec
		}
		defer z.Close()
		r = z
	default:
		stream, err := decodedStream(input, ".tar"+codec, 1)
		if err != nil {
			return hint == ".tar"+codec
		}
		defer stream.Close()
		r = stream
	}
	var block [512]byte
	n, err := io.ReadFull(r, block[:])
	if err != nil {
		return err != io.EOF && err != io.ErrUnexpectedEOF && hint == ".tar"+codec
	}
	return tarHeader(block[:n]) || (hint == ".tar"+codec && block == [512]byte{})
}

func diskSignature(f *os.File, size int64, b []byte) string {
	var buf [8]byte
	at := func(off int64, n int) string {
		if off < 0 || off+int64(n) > size {
			return ""
		}
		if _, err := f.ReadAt(buf[:n], off); err != nil {
			return ""
		}
		return string(buf[:n])
	}
	// UDIF может содержать целый ISO, поэтому сначала проверяем его трейлер.
	if at(size-512, 4) == "koly" {
		return ".dmg"
	}
	switch at(16*2048+1, 5) {
	case "CD001", "BEA01", "NSR02", "NSR03", "CDW02":
		return ".iso"
	}
	if len(b) == 512 && b[510] == 0x55 && b[511] == 0xaa {
		return ".img"
	}
	hfs := at(1024, 2)
	if at(512, 8) == "EFI PART" || at(1080, 2) == "\x53\xef" || hfs == "H+" || hfs == "HX" {
		return ".img"
	}
	return ""
}
