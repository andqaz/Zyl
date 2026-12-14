//go:build !windows

// Восстанавливает права доступа и время записи в пределах рабочего каталога.
package tarstream

import (
	"os"
	"time"
)

func fileMetadata(root *os.Root, name string, f *os.File, t time.Time, mode os.FileMode) error {
	if err := f.Chmod(mode); err != nil {
		return err
	}
	if t.IsZero() {
		return nil
	}
	return root.Chtimes(name, t, t)
}
