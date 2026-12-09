// Работник повторно использует открытый каталог для соседних файлов ZIP.
// Дескриптор принадлежит одному работнику и ограничивает разрешение имён.
package unpack

import (
	"fmt"
	"os"
	"path/filepath"
)

type workerDirectory struct {
	parent string
	dir    *os.Root
}

func (d *workerDirectory) close() {
	if d.dir != nil {
		d.dir.Close()
		d.dir = nil
	}
}

func (d *workerDirectory) extract(root *os.Root, e entry) error {
	if !e.mode.IsRegular() {
		return fmt.Errorf("ожидается обычный файл")
	}
	name, err := localName(e.name)
	if err != nil {
		return err
	}
	parent := filepath.Dir(name)
	if parent == "." {
		return writeEntry(root, name, e)
	}
	if d.dir == nil || d.parent != parent {
		d.close()
		dir, err := root.OpenRoot(parent)
		if os.IsNotExist(err) {
			if err = root.MkdirAll(parent, 0755); err != nil {
				return err
			}
			dir, err = root.OpenRoot(parent)
		}
		if err != nil {
			return err
		}
		d.parent, d.dir = parent, dir
	}
	return writeEntry(d.dir, filepath.Base(name), e)
}
