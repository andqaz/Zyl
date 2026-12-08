// На Unix время восстанавливается относительно корня назначения, права — по открытому файлу.
//go:build !windows

package unpack

import "os"

func restoreFileInfo(root *os.Root, name string, f *os.File, e entry) error {
	if !e.modified.IsZero() {
		if err := root.Chtimes(name, e.modified, e.modified); err != nil {
			return err
		}
	}
	return f.Chmod(e.mode.Perm())
}
