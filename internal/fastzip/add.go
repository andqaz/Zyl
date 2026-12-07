// Добавление дерева файлов в отдельную версию ZIP с сохранением исходных сжатых потоков.
package fastzip

import (
	"archive/zip"
	"fmt"
	"io"
	"path"
	"strings"
)

// Add переносит исходные записи в output без перекодирования и параллельно упаковывает новые файлы из dir.
func Add(archive, dir string, output io.Writer, workers int) error {
	r, err := zip.OpenReader(archive)
	if err != nil {
		return err
	}
	defer r.Close()
	z := zip.NewWriter(output)
	if err := z.SetComment(r.Comment); err != nil {
		return err
	}
	names := make(map[string]bool)
	for _, f := range r.File {
		if f.Flags&1 != 0 {
			return fmt.Errorf("добавление в зашифрованный ZIP не поддерживается")
		}
		name := strings.TrimSuffix(f.Name, "/")
		names[name] = f.Mode().IsDir()
		for parent := path.Dir(name); parent != "." && parent != "/"; parent = path.Dir(parent) {
			if _, ok := names[parent]; !ok {
				names[parent] = true
			}
		}
		if err := z.Copy(f); err != nil {
			return err
		}
	}
	return appendTree(z, dir, workers, 1, names, nil)
}
