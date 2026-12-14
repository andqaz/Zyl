// Работник повторно использует открытый каталог для соседних файлов ZIP и RAR.
// Общие дескрипторы закрываются владельцем после завершения очереди.
package unpack

import (
	"fmt"
	"os"
	"path/filepath"
	"zyl/internal/fileprogress"
)

type workerDirectory struct {
	shared   *rarDirectories
	parent   string
	dir      *os.Root
	borrowed bool
}

func (d *workerDirectory) close() {
	if d.dir != nil && !d.borrowed {
		d.dir.Close()
	}
	d.dir = nil
	d.borrowed = false
}

func (d *workerDirectory) extract(root *os.Root, e entry) error {
	if !e.mode.IsRegular() {
		return fmt.Errorf("ожидается обычный файл")
	}
	fileprogress.Current(e.name)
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
		dir, borrowed, err := d.shared.open(root, parent)
		if err != nil {
			return err
		}
		d.borrowed = borrowed
		d.parent, d.dir = parent, dir
	}
	return writeEntry(d.dir, filepath.Base(name), e)
}
