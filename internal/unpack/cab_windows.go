// Использует системный CAB-декодер libarchive в текущем процессе Windows.
// DLL открывается только из системного каталога; при отсутствии API используется 7-Zip.
package unpack

import (
	"context"
	"fmt"
	"golang.org/x/sys/windows"
	"io"
	"os"
	"runtime"
	"strings"
	"sync"
	"unsafe"
)

var cabinetLibrary = windows.NewLazySystemDLL("archiveint.dll")
var (
	cabNew     = cabinetLibrary.NewProc("archive_read_new")
	cabSupport = cabinetLibrary.NewProc("archive_read_support_format_cab")
	cabOpen    = cabinetLibrary.NewProc("archive_read_open_filename_w")
	cabNext    = cabinetLibrary.NewProc("archive_read_next_header")
	cabSize    = cabinetLibrary.NewProc("archive_entry_size")
	cabName    = cabinetLibrary.NewProc("archive_entry_pathname_w")
	cabRead    = cabinetLibrary.NewProc("archive_read_data")
	cabFree    = cabinetLibrary.NewProc("archive_read_free")
)
var hasCABLibrary = sync.OnceValue(func() bool {
	if unsafe.Sizeof(uintptr(0)) != 8 {
		return false
	}
	for _, p := range []*windows.LazyProc{cabNew, cabSupport, cabOpen, cabNext, cabSize, cabName, cabRead, cabFree} {
		if p.Find() != nil {
			return false
		}
	}
	return true
})

type systemCAB uintptr

func init() { nativeCabinet = extractSystemCAB }

func extractSystemCAB(ctx context.Context, path string, root *os.Root, entries []entry, workers int) (bool, error) {
	if !hasCABLibrary() {
		return false, nil
	}
	name, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return true, err
	}
	raw, _, _ := cabNew.Call()
	if raw == 0 {
		return false, nil
	}
	defer cabFree.Call(raw)
	status, _, _ := cabSupport.Call(raw)
	if int32(status) != 0 {
		return false, nil
	}
	status, _, _ = cabOpen.Call(raw, uintptr(unsafe.Pointer(name)), 128<<10)
	runtime.KeepAlive(name)
	if int32(status) != 0 {
		return false, nil
	}
	stream := systemCAB(raw)
	if err := writeSolidFiles(ctx, root, entries, min(3, workers-1), stream, stream.next); err != nil {
		return true, err
	}
	var h uintptr
	status, _, _ = cabNext.Call(raw, uintptr(unsafe.Pointer(&h)))
	if status != 1 {
		return true, fmt.Errorf("конец каталога CAB не совпадает с индексом")
	}
	return true, nil
}

func (r systemCAB) next(e entry) error {
	var h uintptr
	rc, _, _ := cabNext.Call(uintptr(r), uintptr(unsafe.Pointer(&h)))
	if int32(rc) != 0 {
		return fmt.Errorf("ошибка заголовка CAB %q (%d)", e.name, int32(rc))
	}
	ptr, _, _ := cabName.Call(h)
	size, _, _ := cabSize.Call(h)
	if ptr == 0 || uint64(size) != e.size {
		return fmt.Errorf("заголовок CAB не совпадает с индексом")
	}
	// Строка принадлежит DLL до перехода к следующей записи.
	name := windows.UTF16PtrToString(*(**uint16)(unsafe.Pointer(&ptr)))
	if strings.ReplaceAll(name, "\\", "/") != e.name {
		return fmt.Errorf("порядок файлов CAB не совпадает с индексом")
	}
	return nil
}

func (r systemCAB) Read(data []byte) (int, error) {
	if len(data) == 0 {
		return 0, nil
	}
	n, _, _ := cabRead.Call(uintptr(r), uintptr(unsafe.Pointer(&data[0])), uintptr(len(data)))
	runtime.KeepAlive(data)
	if int64(n) < 0 {
		return 0, fmt.Errorf("ошибка декодирования CAB")
	}
	if n == 0 {
		return 0, io.EOF
	}
	return int(n), nil
}
