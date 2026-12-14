// Адаптеры архивных форматов для планирования распаковки по независимым потокам.
package unpack

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"path/filepath"
	"strings"
	"time"
	"zyl/internal/volumes"
	"zyl/internal/zipname"

	sz "github.com/bodgit/sevenzip"
)

type entry struct {
	// Получает число обработанных байтов очередной порции.
	progress func(int)
	// Имя из каталога архива до проверки и перевода в путь целевой ОС.
	name string
	// Тип записи и права доступа из метаданных архива.
	mode fs.FileMode
	// Время изменения для восстановления после записи.
	modified time.Time
	// Ожидаемое число несжатых байтов.
	size uint64
	// Контрольная сумма из метаданных.
	crc uint32
	// Флаг отделяет отсутствие проверки от корректной суммы, равной нулю.
	checkCRC bool
	reparse  bool
	// Открывает поток данных по требованию, когда работник дошёл до записи.
	open func() (io.ReadCloser, error)
	// Исходная позиция в каталоге 7z для сохранения порядка чтения.
	order int
}
type catalog struct {
	isZIP            bool
	parallelSmallZIP bool
	zipWriteLimit    int
	// Каждую группу читает один декодер, соседние группы можно распределить по работникам.
	groups [][]entry
	// Папки обрабатываем отдельно, чтобы восстановить их время после записи детей.
	directories []entry
	links       []entry
	// Файл архива остаётся открытым, пока записи могут запросить новые потоки.
	closer io.Closer
}

// ErrNative сообщает, что для архива нужен системный декодер, для полной распаковки в чистый рабочий каталог.
var ErrNative = errors.New("требуется штатный декодер 7-Zip")

func openCatalog(path, format string, cp uint) (*catalog, error) {
	// Каталог сохраняет связь записей с открытым архивом на время извлечения.
	c := new(catalog)
	var parts *volumes.Reader
	if base, split := volumes.Base(path); split {
		var err error
		parts, err = volumes.Open(path)
		if err != nil {
			return nil, err
		}
		path = base
		format = strings.ToLower(filepath.Ext(base))
		c.closer = parts
	}
	switch format {
	case ".zip":
		c.isZIP = true
		// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
		var z *zip.Reader
		var err error
		if parts != nil {
			z, err = zip.NewReader(parts, parts.Size())
		} else {
			z, c.closer, err = openZIPSource(path)
		}
		if err != nil {
			if parts != nil {
				parts.Close()
			}
			return nil, err
		}

		if cp == 0 {
			cp = zipname.Detect(z.File)
		}
		buffers := newZIPBuffers()
		z.RegisterDecompressor(zip.Deflate, buffers.zipDecoder(z.File, streamInflater))
		// На больших каталогах libdeflate выгоден и для мелких записей.
		// Дескрипторы и неподдерживаемые методы по-прежнему проверяет archive/zip.
		nativeMinimum := uint64(32 << 10)
		if len(z.File) >= 4096 && bufferedZIP() {
			nativeMinimum = 1 << 10
		}
		var batches zipBatches
		regularFiles := 0
		var largest uint64
		for _, f := range z.File {
			if f.Flags&1 != 0 || (f.Method != zip.Deflate && f.Method != zip.Store) {
				c.closer.Close()
				return nil, ErrNative
			}
			// Запись содержит метаданные и отложенное открытие потока.
			name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
			if err != nil {
				c.closer.Close()
				return nil, err
			}
			e := entry{name: name, mode: f.Mode(), size: f.UncompressedSize64, modified: f.Modified, open: f.Open}
			// Для записей с дескриптором оставляем штатную проверку его полей.
			if f.Method == zip.Deflate && f.Flags&8 == 0 && f.CompressedSize64 > 0 &&
				f.CompressedSize64 <= 8<<20 && f.UncompressedSize64 >= nativeMinimum && f.UncompressedSize64 <= 8<<20 {
				buffers.configureInflate(f, &e)
			}
			if e.mode&fs.ModeSymlink != 0 {
				c.links = append(c.links, e)
				continue
			}
			if e.mode.IsDir() {
				c.addDirectory(e)
			} else if len(z.File) >= 1024 {
				batches.add(c, e)
				regularFiles++
				largest = max(largest, e.size)
			} else {
				c.groups = append(c.groups, []entry{e})
			}
		}
		// Для множества небольших файлов задержку определяют операции файловой
		// системы. Увеличиваем только автоматический пул, ограничивая объём
		// данных у одновременно активных декодеров.
		c.parallelSmallZIP = regularFiles >= 4096 && largest <= 8<<20
		c.zipWriteLimit = buffers.writeLimit(len(z.File))
	case ".7z":
		// Читатель 7z связывает файлы с общими solid-потоками.
		var z *sz.Reader
		var err error
		if parts != nil {
			z, err = sz.NewReader(parts, parts.Size())
		} else {
			var file *sz.ReadCloser
			file, err = sz.OpenReader(path)
			if err == nil {
				z = &file.Reader
				c.closer = file
			}
		}
		if err != nil {
			if parts != nil {
				parts.Close()
			}
			// Типизированная ошибка позволяет определить необходимость штатного декодера.
			var readErr *sz.ReadError
			if errors.As(err, &readErr) && readErr.Encrypted {
				return nil, ErrNative
			}
			return nil, err
		}

		// Отображение номера потока 7z в индекс очереди работников.
		indices := make(map[int]int)
		for order, f := range z.File {
			// Контрольная сумма относится к несжатому содержимому записи.
			e := entry{name: f.Name, mode: f.Mode(), size: f.UncompressedSize, modified: f.Modified, open: f.Open, crc: f.CRC32, checkCRC: true, order: order}
			const fileAttributeReparsePoint = 0x400
			e.reparse = f.Attributes&fileAttributeReparsePoint != 0 && e.mode&fs.ModeSymlink == 0
			if e.reparse || e.mode&fs.ModeSymlink != 0 {
				c.links = append(c.links, e)
				continue
			}
			if e.mode.IsDir() {
				c.addDirectory(e)
				continue
			}
			// Библиотека использует нуль и для отсутствующей CRC. Штатный декодер умеет проверить CRC всего блока.
			if e.size != 0 && e.crc == 0 {
				c.closer.Close()
				return nil, ErrNative
			}
			// Один solid-поток должен целиком попасть в одну группу. Отсутствующий поток получает новую группу.
			index, ok := indices[f.Stream]
			if !ok {
				index = len(c.groups)
				indices[f.Stream] = index
				c.groups = append(c.groups, nil)
			}
			c.groups[index] = append(c.groups[index], e)
		}
	default:
		return nil, fmt.Errorf("ожидается .zip или .7z")
	}
	return c, nil
}

// addDirectory пропускает маркер корня bsdtar. Его метаданные не должны
// менять права или время каталога назначения.
func (c *catalog) addDirectory(e entry) {
	if e.name != "." && e.name != "./" {
		c.directories = append(c.directories, e)
	}
}
