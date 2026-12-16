// Распаковка независимых потоков в закрытый рабочий каталог, принадлежащий вызывающей команде.
package unpack

import (
	"context"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
	"zyl/internal/workload"
)

// Extract записывает обычные файлы в новый пустой каталог dir. workers ограничивает число независимых декодеров.
func Extract(path, dir string, workers int) error {
	return ExtractProgress(path, dir, workers, nil)
}

// ExtractProgress распаковывает архив и при наличии наблюдателя сообщает процент записанных данных.
func ExtractProgress(path, dir string, workers int, progress func(int)) error {
	return ExtractProgressCodePage(path, dir, workers, progress, 0)
}

// ExtractProgressCodePage использует выбранную кодировку старых имён ZIP. Ноль включает распознавание.
func ExtractProgressCodePage(path, dir string, workers int, progress func(int), cp uint) error {
	return ExtractFormat(path, dir, strings.ToLower(filepath.Ext(path)), workers, progress, cp)
}

// ExtractFormat распаковывает архив с уже определённым типом, сохраняя исходный путь для томов.
func ExtractFormat(path, dir, format string, workers int, progress func(int), cp uint) error {
	return ExtractWithLinkPolicy(path, dir, format, workers, progress, cp, nil)
}

// ExtractWithLinkPolicy работает как ExtractFormat. Если передан onSkipped,
// сообщает вызывающему коду о пропущенных абсолютных и служебных Unix-ссылках.
// До согласия пользователя временное дерево нельзя публиковать.
func ExtractWithLinkPolicy(path, dir, format string, workers int, progress func(int), cp uint, onSkipped func()) error {
	if workers < 0 || workers > 8 {
		return fmt.Errorf("допустимо 0–8 работников")
	}
	auto := workers == 0
	if auto {
		workers = min(8, runtime.GOMAXPROCS(0))
	}
	if format == ".cab" {
		return extractCab(path, dir, workers, progress)
	}
	if format == ".rar" {
		if auto {
			// Как в TAR, декодер один, а очередь перекрывает задержки SSD.
			if runtime.GOOS == "windows" && workers >= 2 {
				workers = workload.TarWriters(dir)
			} else {
				workers = min(workers, workload.ExtractWorkers(dir, true))
			}
		}
		return extractRAR(path, dir, workers, progress)
	}
	// Открытый каталог содержит план очередей и владельца файлового дескриптора.
	c, err := openCatalog(path, format, cp)
	if err != nil {
		return err
	}
	defer c.closer.Close()
	total := c.unpackedBytes()
	if auto && len(c.groups) == 1 && format == ".7z" && smallSolid(len(c.groups[0]), total) {
		workers = min(workers, workload.ExtractWorkers(dir, true))
		// Один декодер сохраняет порядок solid-блоков. Дополнительные писатели
		// перекрывают задержки создания файлов даже при двух доступных CPU.
		if runtime.GOOS == "windows" && workers == 2 && runtime.GOMAXPROCS(0) == 2 {
			workers = 4
		}
	}
	if auto && c.isZIP {
		workers = workload.ExtractWorkers(dir, c.parallelSmallZIP)
		if c.zipWriteLimit > 0 {
			workers = min(workers, c.zipWriteLimit)
		}
	}
	if free, err := freeSpace(dir); err == nil && total > free {
		return fmt.Errorf("недостаточно места для распаковки: требуется %d байт, доступно %d", total, free)
	}
	if progress != nil {
		attachProgress(c, total, progress)
	}
	// Все имена из архива разрешаются относительно открытого каталога назначения.
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	for _, e := range c.directories {
		// Путь проверен и локализован относительно каталога назначения.
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		// Родитель создаётся относительно открытого корня до записи дочернего элемента.
		if err := root.MkdirAll(name, 0755); err != nil {
			return err
		}
	}
	// Общая причина отмены сохраняет ошибку первого работника.
	ctx, cancel := context.WithCancelCause(context.Background())
	defer cancel(nil)
	// Признак показывает, взял ли нативный путь ответственность за эти данные.
	if handled, err := nativeStreams(ctx, cancel, path, root, c.groups, workers, len(c.links) != 0); handled {
		if err != nil {
			return err
		}
	} else {
		adaptive := auto && runtime.GOOS == "windows" && c.parallelSmallZIP
		run := func(groups [][]entry, limit int) error {
			return extractGroups(ctx, cancel, root, groups, limit)
		}
		if adaptive {
			ceiling := workload.ZIPWriteCeiling(dir, workers)
			if c.zipWriteLimit > 0 {
				ceiling = min(ceiling, c.zipWriteLimit)
			}
			err = adaptiveZIP(c.groups, workers, ceiling, run)
		} else {
			err = run(c.groups, workers)
		}
		if err != nil {
			return err
		}
	}
	if err := restoreLinks(root, c.links, onSkipped); err != nil {
		return err
	}
	// Устанавливаем времена каталогов после создания всех дочерних файлов.
	for _, e := range c.directories {
		// Путь проверен и локализован относительно каталога назначения.
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		if !e.modified.IsZero() {
			// Ошибка восстановления времени относится к соответствующей записи.
			if err := root.Chtimes(name, e.modified, e.modified); err != nil {
				return err
			}
		}
	}
	if progress != nil {
		progress(100)
	}
	return nil
}

func extractGroups(ctx context.Context, cancel context.CancelCauseFunc, root *os.Root, groups [][]entry, workers int) error {
	// Одна задача содержит целую группу: записи общего solid-потока должны читаться по порядку.
	jobs := make(chan []entry)
	// До выхода из функции все читатели должны освободить архив и каталог назначения.
	var wg sync.WaitGroup
	for range min(workers, len(groups)) {
		wg.Go(func() {
			var directory workerDirectory
			defer directory.close()
			for group := range jobs {
				for _, e := range group {
					if ctx.Err() != nil {
						return
					}
					// Первая ошибка записи останавливает оставшихся работников.
					if err := directory.extract(root, e); err != nil {
						cancel(fmt.Errorf("%s: %w", e.name, err))
						return
					}
				}
			}
		})
	}
dispatch:
	for _, group := range groups {
		select {
		case jobs <- group:
		case <-ctx.Done():
			break dispatch
		}
	}
	close(jobs)
	wg.Wait()
	// Возвращаем исходную ошибку отмены после остановки всех работников.
	return context.Cause(ctx)
}

func localName(name string) (string, error) {
	// bsdtar сохраняет имена от текущего каталога. Убираем только префикс,
	// сохраняя проверку абсолютных путей, пустых компонентов и "..".
	name = strings.TrimPrefix(name, "./")
	name = strings.TrimSuffix(name, "/")
	if name == "." || strings.ContainsAny(name, "\\:") {
		return "", fmt.Errorf("непереносимое имя: %q", name)
	}
	return filepath.Localize(name)
}

func writeEntry(root *os.Root, name string, e entry) error {
	// Поток одной записи открывается только при начале записи файла.
	r, err := e.open()
	if err != nil {
		return err
	}
	// Эксклюзивное создание исключает незаметную замену уже записанного имени.
	f, err := root.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		r.Close()
		return err
	}
	var out io.Writer = f
	var checked *entryWriter
	if e.checkCRC || e.progress != nil {
		checked = &entryWriter{out: f, verify: e.checkCRC, progress: e.progress}
		out = checked
	}
	// Число перенесённых байтов относится к фактическому потоку, даже если чтение завершилось ошибкой.
	n, copyErr := copyEntry(out, r, e.size)
	readErr := r.Close()
	if copyErr == nil {
		copyErr = readErr
	}
	if copyErr == nil && (uint64(n) != e.size || (e.checkCRC && checked.crc != e.crc)) {
		copyErr = fmt.Errorf("не совпадает размер или CRC")
	}
	if copyErr == nil {
		copyErr = restoreFileInfo(root, name, f, e)
	}
	closeErr := f.Close()
	if copyErr != nil {
		return copyErr
	}
	return closeErr
}

// У крупных потоков уменьшаем число системных записей. Для готового блока
// сохраняем прямую передачу WriterTo, не копируя его в промежуточный буфер.
const smallCopySize = 4096

var smallCopyBuffers = sync.Pool{New: func() any { b := make([]byte, smallCopySize); return &b }}
var copyBuffers = sync.Pool{New: func() any { b := make([]byte, 256<<10); return &b }}

func copyEntry(out io.Writer, r io.Reader, size uint64) (int64, error) {
	if size >= 64<<20 {
		return pipelineCopy(out, r)
	}
	if direct, ok := r.(io.WriterTo); ok {
		return direct.WriteTo(out)
	}
	// Для мелких записей io.Copy выделяет новый буфер на каждый файл.
	// Прячем ReaderFrom файла, иначе он обойдёт переданный буфер.
	pool := &copyBuffers
	if size <= smallCopySize {
		pool = &smallCopyBuffers
	}
	b := pool.Get().(*[]byte)
	defer pool.Put(b)
	// Потоковый Deflate часто отдаёт данные окнами по 32 КиБ.
	if size > 32<<10 {
		r = blockReader{r}
	}
	return io.CopyBuffer(struct{ io.Writer }{out}, r, *b)
}
