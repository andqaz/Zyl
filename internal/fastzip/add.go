// Добавление дерева файлов в отдельную версию ZIP с сохранением исходных сжатых потоков.
package fastzip

import (
	"archive/zip"
	"fmt"
	"io"
	"path"
	"strings"
	"zyl/internal/zipname"
)

// Add переносит исходные записи в output без перекодирования и параллельно упаковывает новые файлы из dir.
func Add(archive, dir string, output io.Writer, workers int) error {
	// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
	r, err := zip.OpenReader(archive)
	if err != nil {
		return err
	}
	defer r.Close()
	cp := zipname.Detect(r.File)
	// Центральный каталог будет дописан при закрытии ZIP-писателя.
	z := zip.NewWriter(output)
	// Исходный комментарий является частью метаданных и должен уместиться в новом ZIP.
	if err := z.SetComment(r.Comment); err != nil {
		return err
	}
	// Карта хранит занятые имена и различает файл и каталог.
	names := make(map[string]bool)
	for _, f := range r.File {
		if f.Flags&1 != 0 {
			return fmt.Errorf("добавление в зашифрованный ZIP не поддерживается")
		}
		// Завершающий слеш исключается при поиске родительских папок.
		decoded, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil {
			return err
		}
		name := strings.TrimSuffix(decoded, "/")
		names[name] = f.Mode().IsDir()
		// ZIP может содержать ребёнка без явной записи родительской папки.
		for parent := path.Dir(name); parent != "." && parent != "/"; parent = path.Dir(parent) {
			// Уже известный тип родителя сохраняется.
			if _, ok := names[parent]; !ok {
				names[parent] = true
			}
		}
		// Сжатые байты старой записи копируются без повторного кодирования.
		if err := copyRawEntry(z, f); err != nil {
			return err
		}
	}
	return appendTree(&catalogWriter{Writer: z}, dir, workers, 1, names, nil)
}
