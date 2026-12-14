// Записывает записи TAR относительно открытого каталога. Каждый писатель
// удерживает только последнюю родительскую папку и закрывает её перед восстановлением ссылок.
package tarstream

import (
	"archive/tar"
	"errors"
	"io"
	"os"
	"path/filepath"
	"zyl/internal/fileprogress"
)

type tarFileWriter struct {
	parent string
	dir    *os.Root
}

func (w *tarFileWriter) close() {
	if w.dir != nil {
		w.dir.Close()
		w.dir = nil
	}
}

func (w *tarFileWriter) write(root *os.Root, name string, h *tar.Header, src io.Reader, buf []byte) error {
	fileprogress.Current(name)
	parent := filepath.Dir(name)
	if parent != "." {
		if w.dir == nil || w.parent != parent {
			w.close()
			dir, err := root.OpenRoot(parent)
			if err != nil {
				return err
			}
			w.dir, w.parent = dir, parent
		}
		root, name = w.dir, filepath.Base(name)
	}
	mode := h.FileInfo().Mode().Perm()
	file, err := root.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_WRONLY, mode)
	if err != nil {
		return err
	}
	_, err = io.CopyBuffer(struct{ io.Writer }{file}, src, buf)
	if err == nil {
		err = fileMetadata(root, name, file, h.ModTime, mode)
	}
	return errors.Join(err, file.Close())
}
