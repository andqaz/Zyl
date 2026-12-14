// Восстанавливает время и атрибуты через открытый дескриптор без повторного поиска пути.
package tarstream

import (
	"os"
	"runtime"
	"time"

	"golang.org/x/sys/windows"
)

func fileMetadata(_ *os.Root, _ string, f *os.File, t time.Time, mode os.FileMode) error {
	if !t.IsZero() {
		stamp := windows.NsecToFiletime(t.UnixNano())
		err := windows.SetFileTime(windows.Handle(f.Fd()), nil, &stamp, &stamp)
		runtime.KeepAlive(f)
		if err != nil {
			return err
		}
	}
	if mode.Perm()&0200 == 0 {
		return f.Chmod(mode)
	}
	return nil
}
