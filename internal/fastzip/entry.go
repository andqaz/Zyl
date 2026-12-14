// Подготовка отдельных записей ZIP для последовательной записи общего каталога.
package fastzip

import (
	"archive/zip"
	"bytes"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sync"
	"time"
	"zyl/internal/sourcebytes"

	"github.com/klauspost/compress/flate"
)

// Для небольших записей оба буфера принадлежат
// одному работнику до передачи готового результата в очередь.
const scratchLimit = 64 << 10

type entryScratch struct {
	input  [scratchLimit]byte
	output [scratchLimit + 1024]byte
}

type entry struct {
	// Путь на диске до переименования в пространство имён ZIP.
	path string
	// Заголовок переносит имя и атрибуты к последовательному писателю.
	header zip.FileHeader
}
type result struct {
	openTime time.Duration
	key      contentKey
	indexed  bool
	// Заголовок переносит имя и атрибуты к последовательному писателю.
	header zip.FileHeader
	// Байты одной записи передаются писателю вместе с заголовком.
	data []byte
	// Писатель получит ошибку той записи, на которой остановился работник.
	err error
}

// Отдельные пулы нужны потому, что Reset сохраняет уровень кодировщика.
var pools = map[int]*sync.Pool{1: newPool(1), 5: newPool(5), 9: newPool(9)}

func newPool(level int) *sync.Pool {
	return &sync.Pool{New: func() any {
		// Кодировщик Deflate выделяется или переиспользуется с заранее выбранным уровнем.
		w, err := flate.NewWriter(io.Discard, level)
		if err != nil {
			panic(err)
		}
		return w
	}}
}

// prepare сжимает одну небольшую запись и рассчитывает её контрольную сумму.
func prepare(e entry, encoders *sync.Pool, counter *packCounter, cache *contentCache, level int, slots chan struct{}) (r result) {
	r.header = e.header
	// У мелких файлов Windows длительным бывает само открытие. Занимаем
	// слот кодировщика после него, сохраняя бюджет для крупных записей.
	overlap := runtime.GOOS == "windows" && e.header.UncompressedSize64 >= tinyEntryLimit &&
		e.header.UncompressedSize64 < scratchLimit && e.header.Mode().IsRegular()
	if !overlap {
		slots <- struct{}{}
		defer func() { <-slots }()
	}
	if e.header.FileInfo().IsDir() {
		return
	}
	// В ZIP данные Unix-ссылки содержат путь назначения, в том числе для
	// незакреплённых зависимостей npm. Обход не читает файл за ссылкой.
	if e.header.Mode()&os.ModeSymlink != 0 {
		target, err := os.Readlink(e.path)
		if err != nil {
			r.err = err
			return
		}
		r.data = []byte(filepath.ToSlash(target))
		size := uint64(len(r.data))
		r.header.Method = zip.Store
		r.header.UncompressedSize64, r.header.CompressedSize64 = size, size
		r.header.CRC32 = crc32.ChecksumIEEE(r.data)
		return
	}
	if runtime.GOOS == "windows" && e.header.UncompressedSize64 < tinyEntryLimit {
		buf := make([]byte, int(e.header.UncompressedSize64)+1)
		if n, err, handled := sourcebytes.ReadTinyFile(e.path, buf); handled {
			return finishTiny(e, buf[:n], err, encoders, counter)
		}
	}
	// Файл открывает сам работник только на время подготовки записи.
	var start time.Time
	if overlap {
		start = time.Now()
	}
	f, err := os.Open(e.path)
	if err != nil {
		r.err = err
		return
	}
	defer f.Close()
	if overlap {
		elapsed := time.Since(start)
		slots <- struct{}{}
		defer func() { <-slots }()
		r = prepareFile(f, e, encoders, counter, cache, level, slots)
		r.openTime = elapsed
		return r
	}
	return prepareFile(f, e, encoders, counter, cache, level, slots)
}

func prepareFile(f io.Reader, e entry, encoders *sync.Pool, counter *packCounter, cache *contentCache, level int, slots chan struct{}) (r result) {
	r.header = e.header
	// CRC и итоговый размер заполняются непосредственно в возвращаемом заголовке.
	h := &r.header
	h.Method = zip.Deflate
	// Дополнительный байт позволяет заметить рост файла после обхода каталога.
	if runtime.GOOS == "windows" && h.UncompressedSize64 < tinyEntryLimit {
		buf := make([]byte, int(h.UncompressedSize64)+1)
		n, err := f.Read(buf)
		return finishTiny(e, buf[:n], err, encoders, counter)
	}
	var reader io.Reader = io.LimitReader(counter.reader(f), int64(h.UncompressedSize64)+1)
	if nativeAvailable() && h.UncompressedSize64 >= tinyEntryLimit {
		// Нативному кодировщику нужен непрерывный входной буфер.
		var scratch *entryScratch
		var data []byte
		if h.UncompressedSize64 < scratchLimit && cache != nil && cache.scratch != nil {
			select {
			case scratch = <-cache.scratch:
			default:
				scratch = new(entryScratch)
			}
			// Жёсткие ссылки может параллельно читать сам писатель.
			// Заполненный пул не должен блокировать выдачу результата.
			defer func() {
				select {
				case cache.scratch <- scratch:
				default:
				}
			}()
			data = scratch.input[:h.UncompressedSize64+1]
		} else {
			data = make([]byte, int(h.UncompressedSize64)+1)
		}
		n, err := io.ReadFull(reader, data)
		if err != nil && err != io.ErrUnexpectedEOF && err != io.EOF {
			r.err = err
			return
		}
		data = data[:n]
		if uint64(len(data)) != h.UncompressedSize64 {
			r.err = fmt.Errorf("размер файла изменился: %s", e.path)
			return
		}
		// Готовый блок включает конец потока, поскольку это самостоятельная запись ZIP.
		h.CRC32 = crc32.ChecksumIEEE(data)
		var encoded []byte
		if cache.history != nil && len(data) >= historyMinimum {
			r.key = historyKey(data, false)
			if len(data) < 2*entryChunkSize {
				encoded = cache.encodeKey(data, level, r.key)
			} else {
				encoded = cache.history.read(r.key)
			}
		}
		if scratch != nil {
			encoded = cache.small.encode(data, level, h.CRC32, scratch)
		}
		if encoded == nil {
			encoded = encodeEntry(cache, data, level, slots)
		}
		if encoded != nil {
			r.indexed = cache.history != nil && len(data) >= historyMinimum
			r.data = encoded
			h.CompressedSize64 = uint64(len(encoded))
			return
		}
		reader = bytes.NewReader(data)
	}
	// Буфер хранит сжатый результат до очереди этой записи.
	var out bytes.Buffer
	// Контрольная сумма вычисляется по тем же исходным байтам, которые получает Deflate.
	crc := crc32.NewIEEE()
	// Кодировщик Deflate выделяется или переиспользуется с заранее выбранным уровнем.
	w := encoders.Get().(*flate.Writer)
	defer encoders.Put(w)
	w.Reset(&out)
	// Число перенесённых байтов относится к фактическому потоку, даже если чтение завершилось ошибкой.
	n, err := io.Copy(io.MultiWriter(w, crc), reader)
	if err == nil {
		err = w.Close()
	}
	if err != nil {
		r.err = err
		return
	}
	if uint64(n) != h.UncompressedSize64 {
		r.err = fmt.Errorf("размер файла изменился: %s", e.path)
		return
	}
	h.CRC32 = crc.Sum32()
	r.data = out.Bytes()
	h.CompressedSize64 = uint64(len(r.data))
	return
}
