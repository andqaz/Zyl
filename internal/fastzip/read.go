// Потоковое чтение ровно одной записи обычного ZIP без распаковки на диск.
package fastzip

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"os"
)

// ErrBackend означает, что для чтения нужен внешний кодек или декодер имён.
var ErrBackend = errors.New("требуется расширенный ZIP-декодер")

// List выводит размеры и имена из центрального каталога, не читая данные записей.
func List(path string, output io.Writer) error {
	z, err := zip.OpenReader(path)
	if err != nil {
		return err
	}
	defer z.Close()
	for _, f := range z.File {
		if f.NonUTF8 {
			return ErrBackend
		}
	}
	for _, f := range z.File {
		if _, err := fmt.Fprintf(output, "%12d  %q\n", f.UncompressedSize64, f.Name); err != nil {
			return err
		}
	}
	return nil
}

// Read копирует выбранный файл в output и проверяет его CRC при достижении конца записи.
func Read(path, name string, output io.Writer) error {
	z, err := zip.OpenReader(path)
	if err != nil {
		return err
	}
	defer z.Close()
	var selected *zip.File
	legacy := false
	for _, f := range z.File {
		if f.NonUTF8 {
			legacy = true
		}
		if f.Name != name {
			continue
		}
		if selected != nil {
			return fmt.Errorf("имя встречается дважды: %q", name)
		}
		selected = f
	}
	if selected == nil {
		if legacy {
			return ErrBackend
		}
		return fmt.Errorf("%s: %w", name, os.ErrNotExist)
	}
	if selected.FileInfo().IsDir() {
		return fmt.Errorf("выберите файл внутри каталога")
	}
	if selected.Flags&1 != 0 || (selected.Method != zip.Store && selected.Method != zip.Deflate) {
		return ErrBackend
	}
	r, err := selected.Open()
	if err != nil {
		return err
	}
	defer r.Close()
	_, err = io.Copy(output, r)
	return err
}
