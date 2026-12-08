// Изменение одной записи ZIP с переносом остальных сжатых данных в новый архив.
package fastzip

import (
	"archive/zip"
	"fmt"
	"io"
	"os"
	"time"
	"zyl/internal/zipname"
)

// Replace создаёт обновлённую копию совместимого ZIP. Исходный архив и заменяющий файл открываются только для чтения.
func Replace(source, name, replacement string, output io.Writer) error {
	// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
	src, err := zip.OpenReader(source)
	if err != nil {
		return err
	}
	defer src.Close()
	cp := zipname.Detect(src.File)
	// Меняется только однозначно найденная запись.
	var selected *zip.File
	for _, f := range src.File {
		decoded, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil {
			return err
		}
		if decoded == name {
			if selected != nil {
				return fmt.Errorf("неоднозначное имя: %q", name)
			}
			selected = f
		}
	}
	if selected == nil {
		return fmt.Errorf("%s: %w", name, os.ErrNotExist)
	}
	if selected.Flags&1 != 0 || !selected.Mode().IsRegular() {
		return fmt.Errorf("для замены требуется обычный незашифрованный файл с именем Unicode")
	}
	// Размер и тип берутся у новой версии файла.
	info, err := os.Stat(replacement)
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("замена должна быть обычным файлом")
	}
	// Центральный каталог будет дописан при закрытии ZIP-писателя.
	z := zip.NewWriter(output)
	if err = z.SetComment(src.Comment); err != nil {
		return err
	}
	for _, f := range src.File {
		if f != selected {
			// Сжатые байты старой записи копируются без повторного кодирования.
			if err := copyRawEntry(z, f); err != nil {
				return err
			}
			continue
		}
		// Новый заголовок сохраняет имя и комментарий заменяемой записи.
		comment, err := zipname.Comment(&f.FileHeader)
		if err != nil {
			return err
		}
		h := &zip.FileHeader{Name: name, Comment: comment, Flags: 0x800, UncompressedSize64: uint64(info.Size())}
		h.SetMode(f.Mode())
		h.Modified = time.Unix(info.ModTime().Unix(), 0)
		// Обновлённый архив можно публиковать только после записи замены.
		if err := streamFile(z, replacement, h); err != nil {
			return err
		}
	}
	return z.Close()
}
