// Перепаковывает записи ZIP без промежуточного дерева на диске.
// Декодированные байты одной записи проверяются до передачи обычному кодировщику.
package fastzip

import (
	"archive/zip"
	"bytes"
	"compress/flate"
	"fmt"
	"hash/crc32"
	"io"
	"zyl/internal/fileprogress"
)

// Repack записывает проверенные вызывающим кодом имена в новый архив.
// Крупные записи копируются потоком. Ошибка прерывает запись.
func Repack(out io.Writer, files []*zip.File, level int, report func(int)) error {
	encoders := pools[level]
	if encoders == nil {
		return fmt.Errorf("недопустимый уровень %d", level)
	}
	z := zip.NewWriter(out)
	z.RegisterCompressor(zip.Deflate, func(w io.Writer) (io.WriteCloser, error) { return flate.NewWriter(w, level) })
	cache := contentCache{budget: entryChunkSize, scratch: make(chan *entryScratch, 1)}
	slots := make(chan struct{}, 1)
	var previous int
	for i, file := range files {
		fileprogress.Current(file.Name)
		h, err := zip.FileInfoHeader(file.FileInfo())
		if err != nil {
			return err
		}
		h.Name = file.Name
		h.Flags = 0x800
		h.ReaderVersion = 20
		h.CreatorVersion = h.CreatorVersion&0xff00 | 20
		if file.FileInfo().IsDir() {
			if _, err = z.CreateRaw(h); err != nil {
				return err
			}
		} else if file.UncompressedSize64 > MaxRepackEntry {
			if err := repackStream(z, file, h); err != nil {
				return fmt.Errorf("%s: %w", file.Name, err)
			}
		} else {
			data, err := ReadMember(file)
			if err != nil {
				return err
			}
			r := prepareFile(bytes.NewReader(data), entry{path: file.Name, header: *h}, encoders, nil, &cache, level, slots)
			if r.err != nil {
				return r.err
			}
			// После проверки декодированных байтов можно сохранить более короткий
			// исходный Deflate, не меняя выбранные имена и атрибуты.
			if len(r.data) > len(data) {
				r.data = data
				r.header.Method = zip.Store
				r.header.CompressedSize64 = uint64(len(data))
			}
			if file.Method == zip.Deflate && file.CompressedSize64 < r.header.CompressedSize64 {
				raw, err := file.OpenRaw()
				if err != nil {
					return err
				}
				r.data = make([]byte, int(file.CompressedSize64))
				if _, err := io.ReadFull(raw, r.data); err != nil {
					return err
				}
				r.header.Method = zip.Deflate
				r.header.CompressedSize64 = file.CompressedSize64
			}
			// Writer хранит указатель до завершения центрального каталога.
			// Ссылка на поле r удерживала бы и сжатые данные всех записей.
			*h = r.header
			w, err := z.CreateRaw(h)
			if err != nil {
				return err
			}
			if _, err = w.Write(r.data); err != nil {
				return err
			}
		}
		percent := (i + 1) * 99 / len(files)
		if report != nil && percent != previous {
			report(percent)
			previous = percent
		}
	}
	return z.Close()
}

// ReadMember читает не более 8 МиБ и проверяет CRC, включая нулевое значение.
// Ошибка размера, контрольной суммы или дескриптора останавливает конвертацию.
func ReadMember(file *zip.File) ([]byte, error) {
	if file.UncompressedSize64 > MaxRepackEntry {
		return nil, fmt.Errorf("слишком большая запись %q", file.Name)
	}
	r, err := file.Open()
	if err != nil {
		return nil, err
	}
	defer r.Close()
	data := make([]byte, int(file.UncompressedSize64)+1)
	n := 0
	for n < len(data) {
		k, readErr := r.Read(data[n:])
		n += k
		if readErr == io.EOF {
			break
		}
		if readErr != nil {
			return nil, readErr
		}
		if k == 0 {
			return nil, io.ErrNoProgress
		}
	}
	if n != len(data)-1 || crc32.ChecksumIEEE(data[:n]) != file.CRC32 {
		return nil, zip.ErrChecksum
	}
	return data[:n], nil
}

// MaxRepackEntry ограничивает пик памяти при одновременном чтении и кодировании.
const MaxRepackEntry = 8 << 20
