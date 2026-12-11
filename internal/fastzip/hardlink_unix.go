//go:build linux || darwin

// На Linux и macOS идентификатор и число жёстких ссылок даёт fstat.
package fastzip

import (
	"os"
	"syscall"
)

func stableLinkID(_ *os.File, info os.FileInfo) bool {
	stat, ok := info.Sys().(*syscall.Stat_t)
	return ok && stat.Nlink > 1 && stat.Ino != 0
}
