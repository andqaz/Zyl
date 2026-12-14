// Восстанавливает метаданные через открытый дескриптор нового файла. Такой
// порядок исключает повторные открытия по пути после записи каждого элемента.
package unpack

import (
	"golang.org/x/sys/windows"
	"os"
	"runtime"
)

func restoreFileInfo(_ *os.Root, _ string, f *os.File, e entry) error {
	if !e.modified.IsZero() {
		stamp := windows.NsecToFiletime(e.modified.UnixNano())
		err := windows.SetFileTime(windows.Handle(f.Fd()), nil, &stamp, &stamp)
		runtime.KeepAlive(f)
		if err != nil {
			return err
		}
	}
	// Новый файл создаётся с 0600. Из прав Unix Windows переносит только read-only.
	if e.mode.Perm()&0200 == 0 {
		return f.Chmod(e.mode.Perm())
	}
	return nil
}
