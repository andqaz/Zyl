// Потоковое чтение ровно одной записи обычного ZIP без распаковки на диск.
package fastzip

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"os"
	"zyl/internal/zipname"
)

// ErrBackend означает, что для чтения нужен внешний кодек или декодер имён.
var ErrBackend = errors.New("требуется расширенный ZIP-декодер")

// List выводит размеры и имена из центрального каталога, не читая данные записей.
func List(path string, output io.Writer) error {
	// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
	z, err := zip.OpenReader(path)
	if err != nil {
		return err
	}
	defer z.Close()
	cp := zipname.Detect(z.File)
	for _, f := range z.File {
		name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil {
			return err
		}
		// Отказ получателя каталога является ошибкой команды списка.
		if _, err := fmt.Fprintf(output, "%12d  %q\n", f.UncompressedSize64, name); err != nil {
			return err
		}
	}
	return nil
}

// Read копирует выбранный файл в output и проверяет его CRC при достижении конца записи.
func Read(path, name string, output io.Writer) error {
	// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
	z, err := zip.OpenReader(path)
	if err != nil {
		return err
	}
	defer z.Close()
	cp := zipname.Detect(z.File)
	// Храним совпадение, чтобы обнаружить неоднозначное имя при обходе оставшихся записей.
	var selected *zip.File
	for _, f := range z.File {
		decoded, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil {
			return err
		}
		if decoded != name {
			continue
		}
		if selected != nil {
			return fmt.Errorf("имя встречается дважды: %q", name)
		}
		selected = f
	}
	if selected == nil {
		return fmt.Errorf("%s: %w", name, os.ErrNotExist)
	}
	if selected.FileInfo().IsDir() {
		return fmt.Errorf("выберите файл внутри каталога")
	}
	if selected.Flags&1 != 0 || (selected.Method != zip.Store && selected.Method != zip.Deflate) {
		return ErrBackend
	}
	// Декодируется только запрошенная запись.
	r, err := selected.Open()
	if err != nil {
		return err
	}
	defer r.Close()
	_, err = io.Copy(output, r)
	return err
}
