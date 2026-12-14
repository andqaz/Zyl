// Пакет volumes разбивает ZIP или 7z на совместимые с 7-Zip
// части. Рабочий каталог принадлежит команде pack и очищается вызывающим кодом.
package volumes

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/publish"
)

func part(base string, index int) string { return fmt.Sprintf("%s.%03d", base, index) }

// Base возвращает имя контейнера для нумерованных томов ZIP и 7z.
func Base(path string) (string, bool) {
	ext := filepath.Ext(path)
	if len(ext) < 4 {
		return "", false
	}
	n, err := strconv.Atoi(ext[1:])
	base := strings.TrimSuffix(path, ext)
	if err != nil || n < 1 || part(base, n) != path {
		return "", false
	}
	switch strings.ToLower(filepath.Ext(base)) {
	case ".zip", ".7z":
		return base, true
	}
	return "", false
}

// Проверяем и хвост предыдущей серии, чтобы он не попал в новый архив.
func countParts(base string) (int, error) {
	dir, err := os.Open(filepath.Dir(base))
	if err != nil {
		return 0, err
	}
	defer dir.Close()
	maxPart := 0
	for {
		names, err := dir.Readdirnames(256)
		for _, name := range names {
			prefix, ok := Base(name)
			if ok && strings.EqualFold(prefix, filepath.Base(base)) {
				n, _ := strconv.Atoi(filepath.Ext(name)[1:])
				maxPart = max(maxPart, n)
			}
		}
		if err == io.EOF {
			return maxPart, nil
		}
		if err != nil {
			return 0, err
		}
	}
}

type writer struct {
	base             string
	limit, remaining int64
	index            int
	file             *os.File
}

// Write переключает том только при наличии следующих данных, поэтому
// точное кратное размера не порождает пустой последний файл.
func (w *writer) Write(data []byte) (int, error) {
	written := 0
	for len(data) > 0 {
		if w.remaining == 0 {
			if w.file != nil {
				err := w.file.Close()
				w.file = nil
				if err != nil {
					return written, err
				}
			}
			w.index++
			f, err := os.OpenFile(part(w.base, w.index), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
			if err != nil {
				return written, err
			}
			w.file = f
			w.remaining = w.limit
		}
		n, err := w.file.Write(data[:min(int64(len(data)), w.remaining)])
		written += n
		w.remaining -= int64(n)
		if err != nil {
			return written, err
		}
		data = data[n:]
	}
	return written, nil
}

// Create принимает поток контейнера, пишет его частями заданного размера в
// рабочий каталог и публикует .001 последним. При ошибке удаляет опубликованные
// части своей операции. Каталог с оставшимися частями очищает вызывающий код.
func Create(source, target string, size int64, encode func(io.Writer) error) error {
	if size <= 0 {
		return fmt.Errorf("недопустимый размер тома")
	}
	if n, e := countParts(target); e != nil {
		return e
	} else if n != 0 {
		return fmt.Errorf("том уже существует: %s", part(target, n))
	}
	w := writer{base: source, limit: size}
	buffered := bufio.NewWriterSize(&w, 512<<10)
	err := encode(buffered)
	if err == nil {
		err = buffered.Flush()
	}
	if w.file != nil {
		err = errors.Join(err, w.file.Close())
	}
	if err != nil {
		return err
	}
	if w.index == 0 {
		return io.ErrUnexpectedEOF
	}
	for i := w.index; i > 0; i-- {
		if err = publish.Move(part(source, i), part(target, i)); err != nil {
			for j := i + 1; j <= w.index; j++ {
				err = errors.Join(err, os.Remove(part(target, j)))
			}
			return err
		}
	}
	return nil
}

// Split передаёт готовый архив внешнего кодировщика или проверенный ZIP
// тому же механизму публикации, что и потоковый кодировщик.
func Split(source, target string, size int64) error {
	return Create(source, target, size, func(out io.Writer) error {
		f, err := os.Open(source)
		if err != nil {
			return err
		}
		defer f.Close()
		_, err = io.Copy(out, f)
		return err
	})
}
