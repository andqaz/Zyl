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

	sz "github.com/bodgit/sevenzip"
	"github.com/klauspost/compress/flate"
)

type entry struct {
	progress func(int)
	name     string
	mode     fs.FileMode
	modified time.Time
	size     uint64
	crc      uint32
	checkCRC bool
	open     func() (io.ReadCloser, error)
	order    int
}
type catalog struct {
	groups      [][]entry
	directories []entry
	closer      io.Closer
}

// ErrNative сообщает, что для архива нужен системный декодер, до записи первого файла.
var ErrNative = errors.New("требуется штатный декодер 7-Zip")

func openCatalog(path string) (*catalog, error) {
	c := new(catalog)
	switch strings.ToLower(filepath.Ext(path)) {
	case ".zip":
		z, err := zip.OpenReader(path)
		if err != nil {
			return nil, err
		}
		c.closer = z
		z.RegisterDecompressor(zip.Deflate, func(r io.Reader) io.ReadCloser { return flate.NewReader(r) })
		for _, f := range z.File {
			if f.NonUTF8 || f.Flags&1 != 0 || (f.Method != zip.Deflate && f.Method != zip.Store) {
				z.Close()
				return nil, ErrNative
			}
			e := entry{name: f.Name, mode: f.Mode(), size: f.UncompressedSize64, modified: f.Modified, open: f.Open}
			if e.mode.IsDir() {
				c.directories = append(c.directories, e)
			} else {
				c.groups = append(c.groups, []entry{e})
			}
		}
	case ".7z":
		z, err := sz.OpenReader(path)
		if err != nil {
			var readErr *sz.ReadError
			if errors.As(err, &readErr) && readErr.Encrypted {
				return nil, ErrNative
			}
			return nil, err
		}
		c.closer = z
		indices := make(map[int]int)
		for order, f := range z.File {
			e := entry{name: f.Name, mode: f.Mode(), size: f.UncompressedSize, modified: f.Modified, open: f.Open, crc: f.CRC32, checkCRC: true, order: order}
			if e.mode.IsDir() {
				c.directories = append(c.directories, e)
				continue
			}
			// Библиотека использует нуль и для отсутствующей CRC. Штатный декодер умеет проверить CRC всего блока.
			if e.size != 0 && e.crc == 0 {
				z.Close()
				return nil, ErrNative
			}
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
