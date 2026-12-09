// Канал между TAR и нативным XZ и BZip2 передаёт крупные блоки без частых
// переключений процессов. Дочерние дескрипторы дублирует os/exec.
package tarstream

import (
	"os"

	"golang.org/x/sys/windows"
)

func codecPipe() (*os.File, *os.File, error) {
	var read, write windows.Handle
	if err := windows.CreatePipe(&read, &write, nil, codecPipeBufferSize); err != nil {
		return nil, nil, err
	}
	return os.NewFile(uintptr(read), "codec-read"), os.NewFile(uintptr(write), "codec-write"), nil
}
