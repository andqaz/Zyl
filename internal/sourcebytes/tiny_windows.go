// Читает обычный короткий файл одним синхронным запросом Windows.
// При невозможности открытия оставляет обычному пути os.Open обработку
// длинных имён и ошибок. Буфер вмещает один дополнительный байт для проверки роста.
package sourcebytes

import (
	"os"
	"syscall"
)

// ReadTinyFile возвращает число прочитанных байтов и ошибку. При false
// вызывающий должен использовать обычное открытие файла, включая длинные пути.
func ReadTinyFile(path string, buf []byte) (int, error, bool) {
	name, err := syscall.UTF16PtrFromString(path)
	if err != nil {
		return 0, nil, false
	}
	h, err := syscall.CreateFile(name, syscall.GENERIC_READ, syscall.FILE_SHARE_READ|syscall.FILE_SHARE_WRITE, nil, syscall.OPEN_EXISTING, syscall.FILE_ATTRIBUTE_NORMAL, 0)
	if err != nil {
		return 0, nil, false
	}
	defer syscall.CloseHandle(h)
	var n uint32
	if err = syscall.ReadFile(h, buf, &n, nil); err != nil {
		return 0, &os.PathError{Op: "read", Path: path, Err: err}, true
	}
	return int(n), nil, true
}
