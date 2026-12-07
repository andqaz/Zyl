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
	// Центральный каталог будет дописан при закрытии ZIP-писателя.
	z := zip.NewWriter(output)
	return appendTree(z, root, workers, 1, nil, nil)
}

// PackLevel записывает ZIP с уровнем Deflate 1, 5 или 9 и указанным бюджетом работников.
func PackLevel(root string, output io.Writer, workers, level int) error {
	return PackProgress(root, output, workers, level, nil)
}

// PackProgress сообщает долю обработанных входных байтов, оставляя публикацию результата вызывающему коду.
func PackProgress(root string, output io.Writer, workers, level int, report func(int)) error {
	// Подсчёт входных байтов нужен только при подписке на прогресс.
	counter, err := countSources(root, report)
	if err != nil {
		return err
	}
	return appendTree(zip.NewWriter(output), root, workers, level, nil, counter)
}

func appendTree(z *zip.Writer, root string, workers, level int, existing map[string]bool, counter *packCounter) error {
	// Пул выбранного уровня можно разделять между параллельными записями.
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
	// Снимает голову очереди и передаёт готовую запись единственному ZIP-писателю.
	flush := func() error {
		// Получаем именно старший результат, даже если следующие файлы сжались быстрее.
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
	// Ошибка обхода учитывается наравне с ошибкой обработки файла.
	err := filepath.WalkDir(root, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if path == root && d.IsDir() {
			return nil
		}
		// Тип файла и размер фиксируются до передачи в обработку.
		info, err := d.Info()
		if err != nil {
			return err
		}
		if !info.IsDir() && !info.Mode().IsRegular() {
			return fmt.Errorf("неподдерживаемый тип файла: %s", path)
		}
		// Атрибуты исходного файла переходят в заголовок ZIP. Имя внутри архива задаётся отдельно.
		h, err := zip.FileInfoHeader(info)
		if err != nil {
			return err
		}
		// Относительный путь нужен для проверки вложенности или для имени записи без абсолютного префикса.
		name, err := filepath.Rel(root, path)
		if err != nil {
			return err
		}
		if path == root {
			name = filepath.Base(root)
		}
		h.Name = filepath.ToSlash(name)
		// Карта существующих имён различает обычный файл и папку.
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
				// Ошибка ожидающей записи останавливает публикацию всего ZIP.
				if err := flush(); err != nil {
					return err
				}
			}
			return streamFileProgress(z, path, h, counter)
		}
		// Буфер на один результат не удерживает завершившегося работника.
		ch := make(chan result, 1)
		pending = append(pending, ch)
		go func() { ch <- prepare(entry{path, *h}, encoders, counter, &cache, level) }()
		if len(pending) == limit {
			return flush()
		}
		return nil
	})
	for len(pending) > 0 {
		// Ошибка записи не должна затереть более раннюю ошибку обхода.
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
	// Исходный файл открыт только на время потоковой передачи.
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	// Размер из заголовка проверяется по фактически прочитанным байтам.
	size := int64(h.UncompressedSize64)
	h.Method = zip.Deflate
	// Содержимое идёт в одну запись ZIP через зарегистрированный компрессор.
	w, err := z.CreateHeader(h)
	if err != nil {
		return err
	}
	// Число перенесённых байтов относится к фактическому потоку, даже если чтение завершилось ошибкой.
	n, err := io.Copy(w, counter.reader(f))
	if err == nil && n != size {
		return fmt.Errorf("размер файла изменился: %s", path)
	}
	return err
}
