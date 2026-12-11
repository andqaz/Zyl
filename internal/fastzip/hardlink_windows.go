// Проверяет, что том Windows предоставил ненулевой идентификатор файла
// и что открытый объект действительно имеет несколько жёстких ссылок.
package fastzip

import (
	"golang.org/x/sys/windows"
	"os"
)

func stableLinkID(f *os.File, _ os.FileInfo) bool {
	var id windows.ByHandleFileInformation
	return windows.GetFileInformationByHandle(windows.Handle(f.Fd()), &id) == nil &&
		id.NumberOfLinks > 1 && (id.FileIndexHigh != 0 || id.FileIndexLow != 0)
}
