// Распознаёт наборы WinZip .z01 … .zip по конечной записи каталога.
// Возвращает поток для чтения каталога. Смещения данных внутри записей
// относятся к отдельным дискам, поэтому распаковку выполняет 7-Zip.
package volumes

import (
	"archive/zip"
	"encoding/binary"
	"errors"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"strconv"
	"strings"
)

// IsZipSegment проверяет расширение тома .z01–.z99 без обращения к диску.
func IsZipSegment(path string) bool {
	ext := filepath.Ext(path)
	return len(ext) == 4 && (ext[1] == 'z' || ext[1] == 'Z') && ext[2] >= '0' && ext[2] <= '9' && ext[3] >= '0' && ext[3] <= '9' && ext[2:] != "00"
}

// OpenWinZIP открывает все части по имени любого тома. Для обычного ZIP
// возвращает nil без ошибки. Вызывающий код закрывает непустой Reader.
func OpenWinZIP(path string) (*Reader, error) {
	ext := filepath.Ext(path)
	base := strings.TrimSuffix(path, ext)
	last := path
	selected := 0
	if !strings.EqualFold(ext, ".zip") {
		if !IsZipSegment(path) {
			return nil, nil
		}
		n, _ := strconv.Atoi(ext[2:])
		selected = n
		last = base + ".zip"
		if ext[1] == 'Z' {
			last = base + ".ZIP"
		}
	}
	f, err := os.Open(last)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return nil, err
	}
	r := new(Reader)
	count, err := r.lastZIPDisk(f, info.Size())
	if errors.Is(err, zip.ErrFormat) && selected == 0 {
		// Обычный ZIP может иметь хвост после комментария. Оставляем
		// решение штатному декодеру, если признаков томов не найдено.
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	if selected > count {
		return nil, fmt.Errorf("том %s отсутствует в каталоге ZIP", filepath.Base(path))
	}
	if count == 0 {
		return nil, nil
	}
	if count >= maxOpenParts {
		return nil, ErrManyParts
	}
	prefix := base + ".z"
	if strings.HasSuffix(last, ".ZIP") {
		prefix = base + ".Z"
	}
	for i := 1; i <= count+1; i++ {
		name := last
		if i <= count {
			name = fmt.Sprintf("%s%02d", prefix, i)
		}
		part, size, err := openPart(name, 0, false)
		if err != nil {
			return nil, errors.Join(err, r.Close())
		}
		r.files = append(r.files, part)
		if size > math.MaxInt64-r.total {
			return nil, errors.Join(zip.ErrFormat, r.Close())
		}
		r.total += size
		r.ends = append(r.ends, r.total)
	}
	// archive/zip ожидает однодисковый указатель ZIP64. Заменяем только
	// 20 байт в представлении ReaderAt, исходные тома открыты для чтения.
	if len(r.locator) > 0 {
		disk := int(binary.LittleEndian.Uint32(r.locator[4:]))
		pos := binary.LittleEndian.Uint64(r.locator[8:])
		if disk < 0 || disk >= len(r.ends) || pos >= uint64(r.ends[disk]-r.start(disk)) {
			return nil, errors.Join(zip.ErrFormat, r.Close())
		}
		r.locatorOffset += r.start(count)
		binary.LittleEndian.PutUint32(r.locator[4:], 0)
		binary.LittleEndian.PutUint64(r.locator[8:], uint64(r.start(disk))+pos)
		binary.LittleEndian.PutUint32(r.locator[16:], 1)
	}
	return r, nil
}

// Размер комментария отличает настоящую конечную запись от сигнатуры в данных.
func (r *Reader) lastZIPDisk(f *os.File, size int64) (int, error) {
	const header = 22
	for _, limit := range []int64{1024, header + math.MaxUint16} {
		b := make([]byte, min(limit, size))
		if _, err := f.ReadAt(b, size-int64(len(b))); err != nil {
			return 0, err
		}
		for i := len(b) - header; i >= 0; i-- {
			if string(b[i:i+4]) != "PK\x05\x06" || i+header+int(binary.LittleEndian.Uint16(b[i+20:])) != len(b) {
				continue
			}
			disk := binary.LittleEndian.Uint16(b[i+4:])
			large := disk == math.MaxUint16 || binary.LittleEndian.Uint16(b[i+10:]) == math.MaxUint16 ||
				binary.LittleEndian.Uint32(b[i+12:]) == math.MaxUint32 || binary.LittleEndian.Uint32(b[i+16:]) == math.MaxUint32
			if disk != 0 && large {
				offset := size - int64(len(b)) + int64(i) - 20
				buf := make([]byte, 20)
				if _, err := f.ReadAt(buf, offset); err == nil && string(buf[:4]) == "PK\x06\x07" {
					n := binary.LittleEndian.Uint32(buf[16:])
					if n < 2 || n > maxOpenParts {
						return 0, ErrManyParts
					}
					r.locatorOffset = offset
					r.locator = buf
					return int(n) - 1, nil
				}
			}
			return int(disk), nil
		}
		if size <= limit {
			break
		}
	}
	return 0, zip.ErrFormat
}

func (r *Reader) start(i int) int64 {
	if i == 0 {
		return 0
	}
	return r.ends[i-1]
}
