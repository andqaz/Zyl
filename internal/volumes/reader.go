// Чтение многотомного контейнера как единого io.ReaderAt для ZIP и 7z.
// Декодеры могут одновременно запрашивать диапазоны на границах частей.
package volumes

import (
	"errors"
	"fmt"
	"io"
	"math"
	"os"
	"sort"
)

// Reader объединяет равные двоичные части либо тома WinZip с разными границами.
// После завершения всех декодеров владелец обязан вызвать Close.
type Reader struct {
	files         []*os.File
	width, total  int64
	ends          []int64
	locatorOffset int64
	locator       []byte
}

// ErrManyParts переключает декодирование на последовательную сборку,
// ограничивая число одновременно открытых дескрипторов.
var ErrManyParts = errors.New("слишком много томов для одновременного открытия")

const maxOpenParts = 64

// Open проверяет наличие и длину частей. При ошибке закрывает уже открытые тома.
func Open(path string) (*Reader, error) {
	base, ok := Base(path)
	if !ok {
		return nil, fmt.Errorf("неверное имя тома")
	}
	if _, err := os.Lstat(path); err != nil {
		return nil, err
	}
	count, err := countParts(base)
	if err != nil {
		return nil, err
	}
	if count == 0 {
		return nil, os.ErrNotExist
	}
	if count > maxOpenParts {
		return nil, ErrManyParts
	}
	r := new(Reader)
	for i := 1; i <= count; i++ {
		f, n, err := openPart(part(base, i), r.width, i == count)
		if err != nil {
			return nil, errors.Join(err, r.Close())
		}
		r.files = append(r.files, f)
		if i == 1 {
			r.width = n
		}
		if n > math.MaxInt64-r.total {
			return nil, errors.Join(errors.New("слишком большой архив"), r.Close())
		}
		r.total += n
	}
	return r, nil
}

// Paths возвращает упорядоченные пути открытых частей для повторной проверки их идентичности.
func (r *Reader) Paths() []string {
	paths := make([]string, len(r.files))
	for i, f := range r.files {
		paths[i] = f.Name()
	}
	return paths
}

// Size возвращает суммарную длину контейнера в байтах.
func (r *Reader) Size() int64 { return r.total }

// Close освобождает все тома и возвращает ошибки закрытия файлов.
func (r *Reader) Close() error {
	var err error
	for _, f := range r.files {
		err = errors.Join(err, f.Close())
	}
	r.files = nil
	return err
}

// ReadAt выполняет независимое чтение по смещению в контейнере.
// При выходе за последний том возвращает число прочитанных байтов и io.EOF.
func (r *Reader) ReadAt(p []byte, off int64) (int, error) {
	if off < 0 {
		return 0, os.ErrInvalid
	}
	n := 0
	for len(p) > 0 {
		if off >= r.total {
			return n, io.EOF
		}
		var index, pos, available int64
		if r.ends == nil {
			index, pos = off/r.width, off%r.width
			available = min(r.width-pos, r.total-off)
		} else {
			i := sort.Search(len(r.ends), func(i int) bool { return r.ends[i] > off })
			index = int64(i)
			pos = off - r.start(i)
			available = r.ends[i] - off
		}
		block := min(int64(len(p)), available)
		got, err := r.files[index].ReadAt(p[:block], pos)
		if len(r.locator) > 0 {
			start := max(off, r.locatorOffset)
			end := min(off+int64(got), r.locatorOffset+int64(len(r.locator)))
			if start < end {
				copy(p[start-off:end-off], r.locator[start-r.locatorOffset:])
			}
		}
		n += got
		if err != nil {
			return n, err
		}
		off += int64(got)
		p = p[got:]
	}
	return n, nil
}
