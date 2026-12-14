// Формирование ZIP с ограниченным числом параллельных записей и потоковой обработкой крупных файлов.
package fastzip

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
	"unicode/utf8"
	"zyl/internal/fileprogress"
	"zyl/internal/workload"
)

const memoryEntryLimit = 8 << 20
const tinyEntryLimit = 64

// Pack записывает каталог root в output. workers задаёт число параллельных задач (0 автоматически).
// Ошибки чтения или записи возвращаются вызывающему коду, которому принадлежит выходной поток.
func Pack(root string, output io.Writer, workers int) error {
	// Центральный каталог будет дописан при закрытии ZIP-писателя.
	return PackProgress(root, output, workers, 1, nil)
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
	writer := newCatalogWriter(output)
	err = appendTree(writer, root, workers, level, nil, counter)
	if cleanupErr := writer.cleanup(); cleanupErr != nil {
		return errors.Join(err, cleanupErr)
	}
	return err
}

func appendTree(z *catalogWriter, root string, workers, level int, existing map[string]bool, counter *packCounter) error {
	history := z.history
	// Пул выбранного уровня можно разделять между параллельными записями.
	encoders := pools[level]
	if encoders == nil {
		return fmt.Errorf("неподдерживаемый уровень Deflate: %d", level)
	}
	// Количество работников ограничивает и число результатов, ожидающих записи.
	limit := workers
	if workers < 0 || workers > 8 {
		return fmt.Errorf("число работников должно быть от 0 до 8")
	}
	if workers == 0 {
		if history == nil && existing == nil {
			limit = workload.StreamWorkers()
		} else {
			limit = workload.PackWorkers()
		}
	}
	// Все файлы этой упаковки используют один уровень сжатия и могут делить готовые блоки.
	cache := contentCache{history: history, budget: limit * entryChunkSize}
	queueBudget := int64(limit) * memoryEntryLimit
	if nativeAvailable() {
		cache.scratch = make(chan *entryScratch, limit)
	}
	if history != nil {
		// Повторы крупных блоков доступны из уже записанного ZIP.
		cache.budget = min(cache.budget, 2*entryChunkSize)
		queueBudget = max(memoryEntryLimit, queueBudget/2)
	}
	blocks := make(chan []byte, limit)
	slots := make(chan struct{}, limit)
	var links hardlinkRun
	readAhead := sync.OnceValue(func() readBuffers { return newReadBuffers(workload.ZIPReadAhead(root, limit)) })
	z.compressor = func(w io.Writer) (io.WriteCloser, error) {
		return &blockWriter{output: w, workers: limit, level: level, cache: &cache, buffers: blocks}, nil
	}
	z.RegisterCompressor(zip.Deflate, z.compressor)
	queue := newEntryQueue(limit)
	defer close(queue.jobs)
	openLimit := limit
	var sample openSample
	work := func(e entry) result {
		if !e.header.Mode().IsDir() {
			fileprogress.Current(e.header.Name)
		}
		return prepare(e, encoders, counter, &cache, level, slots)
	}
	flush := func() error {
		header, r := queue.take()
		if r.err != nil {
			return r.err
		}
		if workers == 0 && limit >= 4 && !sample.done && sample.observe(r.openTime) {
			openLimit = workload.ZIPOpenWorkers(root, limit, sample.stalled())
		}
		// CreateRaw удерживает указатель до закрытия ZIP. Возвращаем
		// результат в исходный заголовок, не выделяя второй на каждый файл.
		*header = r.header
		if err := z.next(header); err != nil {
			return err
		}
		w, err := z.CreateRaw(header)
		if err != nil {
			return err
		}
		_, err = w.Write(r.data)
		if err == nil && r.indexed {
			return history.remember(r.key, r.data)
		}
		return err
	}
	// Обход строит пути через filepath.Join. Общий префикс дерева можно
	// убрать без повторной нормализации обоих путей на каждой записи.
	prefix := filepath.Clean(root)
	if !strings.HasSuffix(prefix, string(filepath.Separator)) {
		prefix += string(filepath.Separator)
	}
	err := walkSources(root, func(path string, info fs.FileInfo, err error) error {
		if err != nil {
			return err
		}
		if path == root && info.IsDir() {
			return nil
		}
		// Системный каталог временных файлов может находиться внутри обхода.
		if z.spool != nil && info.Name() == z.spoolName {
			temp, err := z.spool.Stat()
			if err != nil {
				return err
			}
			if os.SameFile(info, temp) {
				return nil
			}
		}
		h, err := sourceHeader(path, info)
		if err != nil {
			return err
		}
		name, matched := strings.CutPrefix(path, prefix)
		if path == root {
			name = filepath.Base(root)
		} else if !matched {
			// Например, Join удаляет начальное "./" у относительных путей.
			name, err = filepath.Rel(root, path)
			if err != nil {
				return err
			}
		}
		h.Name = filepath.ToSlash(name)
		// Карта существующих имён различает обычный файл и папку.
		if directory, exists := existing[h.Name]; exists {
			if directory == h.Mode().IsDir() {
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
		if h.Mode().IsDir() {
			h.Name += "/"
			h.UncompressedSize64 = 0
			h.UncompressedSize = 0
		}
		if info.Size() > memoryEntryLimit && info.Mode().IsRegular() {
			for queue.count > 0 {
				// Ошибка ожидающей записи останавливает публикацию всего ZIP.
				if err := flush(); err != nil {
					return err
				}
			}
			if err := z.next(h); err != nil {
				return err
			}
			fileprogress.Current(h.Name)
			return streamFileProgress(z.Writer, path, h, counter, readAhead())
		}
		// Буфер на один результат не удерживает завершившегося работника.
		for queue.count > 0 && (queue.count == len(queue.ring) || queue.bytes+info.Size() > queueBudget) {
			if err := flush(); err != nil {
				return err
			}
		}
		if links.match(info) {
			ready, err := links.prepare(path, *h, info, encoders, counter, &cache, level, slots)
			if err != nil {
				return err
			}
			if ready != nil {
				queue.reserve(info.Size(), h).ready = ready
				return nil
			}
		}
		queue.submit(queue.reserve(info.Size(), h), entry{path, *h}, openLimit, work)
		return nil
	})
	for queue.count > 0 {
		// Ошибка записи не должна затереть более раннюю ошибку обхода.
		if e := flush(); err == nil {
			err = e
		}
	}
	if err != nil {
		return err
	}
	return z.finish()
}

func streamFile(z *zip.Writer, path string, h *zip.FileHeader) error {
	return streamFileProgress(z, path, h, nil, nil)
}

// Крупный файл читаем целыми блоками Deflate вместо коротких чтений io.Copy.
// Пул общий для последовательных файлов, без выделения памяти на каждый блок.
var streamBuffers = sync.Pool{New: func() any { return new([blockSize]byte) }}

func streamFileProgress(z *zip.Writer, path string, h *zip.FileHeader, counter *packCounter, buffers readBuffers) error {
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
	var n int64
	reader := counter.reader(f)
	if buffers != nil {
		n, err = buffers.copyAhead(w, reader)
	} else {
		buf := streamBuffers.Get().(*[blockSize]byte)
		defer streamBuffers.Put(buf)
		n, err = io.CopyBuffer(w, struct{ io.Reader }{reader}, buf[:])
	}
	if err == nil && n != size {
		return fmt.Errorf("размер файла изменился: %s", path)
	}
	return err
}

// sourceHeader переносит метаданные источника в ZIP без обхода каталогов за ссылками.
func sourceHeader(path string, info fs.FileInfo) (*zip.FileHeader, error) {
	h, err := zip.FileInfoHeader(info)
	if err != nil {
		return nil, err
	}
	mode := info.Mode()
	if mode.IsRegular() || mode.IsDir() || mode&fs.ModeSymlink != 0 {
		return h, nil
	}
	if runtime.GOOS == "windows" && mode&fs.ModeIrregular != 0 {
		// На Windows Readlink распознаёт mount point (junction), в том числе
		// когда цель недоступна. Сохраняем цель как метаданные, а сам каталог
		// извлекается обычной пустой папкой, без привязки к чужому диску.
		target, readErr := os.Readlink(path)
		if readErr == nil {
			h.SetMode(fs.ModeDir | mode.Perm())
			h.Comment = "Windows junction: " + target
			return h, nil
		}
		return nil, fmt.Errorf("неподдерживаемый тип файла: %s: %w", path, readErr)
	}
	return nil, fmt.Errorf("неподдерживаемый тип файла: %s", path)
}
