// Формирование ZIP с ограниченным числом параллельных записей и потоковой обработкой крупных файлов.
package fastzip

import (
	"archive/zip"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"unicode/utf8"
)

const memoryEntryLimit = 8 << 20

// Pack записывает каталог root в output. workers задаёт число параллельных задач (0 автоматически).
// Ошибки чтения или записи возвращаются вызывающему коду, которому принадлежит выходной поток.
func Pack(root string, output io.Writer, workers int) error {
	z := zip.NewWriter(output)
	return appendTree(z, root, workers, 1, nil, nil)
}

// PackLevel записывает ZIP с уровнем Deflate 1, 5 или 9 и указанным бюджетом работников.
func PackLevel(root string, output io.Writer, workers, level int) error {
	return PackProgress(root, output, workers, level, nil)
}

// PackProgress сообщает долю обработанных входных байтов, оставляя публикацию результата вызывающему коду.
func PackProgress(root string, output io.Writer, workers, level int, report func(int)) error {
	counter, err := countSources(root, report)
	if err != nil {
		return err
	}
	return appendTree(zip.NewWriter(output), root, workers, level, nil, counter)
}

func appendTree(z *zip.Writer, root string, workers, level int, existing map[string]bool, counter *packCounter) error {
	encoders := pools[level]
	if encoders == nil {
		return fmt.Errorf("неподдерживаемый уровень Deflate: %d", level)
	}
	// Количество работников ограничивает и число результатов, ожидающих записи.
	limit := min(8, runtime.GOMAXPROCS(0))
	if workers < 0 || workers > 8 {
		return fmt.Errorf("число работников должно быть от 0 до 8")
	}
	if workers > 0 {
		limit = workers
	}
	// Все файлы этой упаковки используют один уровень сжатия и могут делить готовые блоки.
	var cache contentCache
	z.RegisterCompressor(zip.Deflate, func(w io.Writer) (io.WriteCloser, error) {
		return &blockWriter{output: w, workers: limit, level: level, cache: &cache}, nil
	})
	// Порядок каналов совпадает с обходом: быстрая задача не обгонит предыдущую запись в ZIP.
	pending := make([]chan result, 0, limit)
	flush := func() error {
		r := <-pending[0]
		pending = pending[1:]
		if r.err != nil {
			return r.err
		}
		// Заголовок и сжатые байты уже подготовлены работником. Повторный Deflate здесь испортил бы запись.
		w, err := z.CreateRaw(&r.header)
		if err != nil {
			return err
		}
		_, err = w.Write(r.data)
		return err
	}
	err := filepath.WalkDir(root, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if path == root && d.IsDir() {
			return nil
		}
		info, err := d.Info()
		if err != nil {
			return err
		}
		if !info.IsDir() && !info.Mode().IsRegular() {
			return fmt.Errorf("неподдерживаемый тип файла: %s", path)
		}
		h, err := zip.FileInfoHeader(info)
		if err != nil {
			return err
		}
		name, err := filepath.Rel(root, path)
		if err != nil {
			return err
		}
		if path == root {
			name = filepath.Base(root)
		}
		h.Name = filepath.ToSlash(name)
		if directory, exists := existing[h.Name]; exists {
			if directory == info.IsDir() {
				return nil
			}
			return fmt.Errorf("имя уже занято в ZIP: %q", h.Name)
		}
		if !utf8.ValidString(h.Name) || strings.Contains(h.Name, "\\") {
			return fmt.Errorf("непереносимое имя: %s", name)
		}
		h.Flags |= 0x800
		h.ReaderVersion = 20
		h.CreatorVersion = h.CreatorVersion&0xff00 | 20
		if info.IsDir() {
			h.Name += "/"
			h.UncompressedSize64 = 0
			h.UncompressedSize = 0
		}
		if info.Size() > memoryEntryLimit && !info.IsDir() {
			for len(pending) > 0 {
				if err := flush(); err != nil {
					return err
				}
			}
			return streamFileProgress(z, path, h, counter)
		}
		ch := make(chan result, 1)
		pending = append(pending, ch)
		go func() { ch <- prepare(entry{path, *h}, encoders, counter, &cache, level) }()
		if len(pending) == limit {
			return flush()
		}
		return nil
	})
	for len(pending) > 0 {
		if e := flush(); err == nil {
			err = e
		}
	}
	if err != nil {
		return err
	}
	return z.Close()
}

func streamFile(z *zip.Writer, path string, h *zip.FileHeader) error {
	return streamFileProgress(z, path, h, nil)
}

func streamFileProgress(z *zip.Writer, path string, h *zip.FileHeader, counter *packCounter) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	size := int64(h.UncompressedSize64)
	h.Method = zip.Deflate
	w, err := z.CreateHeader(h)
	if err != nil {
		return err
	}
	n, err := io.Copy(w, counter.reader(f))
	if err == nil && n != size {
		return fmt.Errorf("размер файла изменился: %s", path)
	}
	return err
}
