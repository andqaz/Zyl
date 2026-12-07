// Загружает поставляемый рядом с Zyl модуль Deflate по абсолютному пути и кодирует независимый буфер.
package fastzip

import (
	"os"
	"path/filepath"
	"runtime"
	"sync"
	"unsafe"

	"golang.org/x/sys/windows"
)

type deflateFunctions struct{ alloc, free, bound, whole, segment *windows.Proc }

var loadDeflate = sync.OnceValue(func() *deflateFunctions {
	exe, err := os.Executable()
	if err != nil {
		return nil
	}
	dll, err := windows.LoadDLL(filepath.Join(filepath.Dir(exe), "zyl-deflate.dll"))
	if err != nil {
		return nil
	}
	var api deflateFunctions
	for _, export := range []struct {
		name string
		dest **windows.Proc
	}{
		{"libdeflate_alloc_compressor", &api.alloc}, {"libdeflate_free_compressor", &api.free},
		{"libdeflate_deflate_compress_bound", &api.bound}, {"libdeflate_deflate_compress", &api.whole}, {"zyl_deflate_segment", &api.segment}} {
		*export.dest, err = dll.FindProc(export.name)
		if err != nil {
			dll.Release()
			return nil
		}
	}
	return &api
})

// Контекст кодировщика принадлежит одному работнику. Ограниченный пул сохраняет таблицы поиска между файлами.
var nativeWorkers = map[int]chan uintptr{6: make(chan uintptr, 8), 7: make(chan uintptr, 8), 10: make(chan uintptr, 8), 12: make(chan uintptr, 8)}

func nativeAvailable() bool { return loadDeflate() != nil }

func nativeEncode(src []byte, level int, continuation bool) []byte {
	api := loadDeflate()
	if api == nil || len(src) < 64 {
		return nil
	}
	quality := 6
	if level == 5 {
		quality = 7
		if len(src) >= 512<<10 {
			quality = 10
		}
	} else if level == 9 {
		quality = 12
	}
	var handle uintptr
	workers := nativeWorkers[quality]
	select {
	case handle = <-workers:
	default:
		handle, _, _ = api.alloc.Call(uintptr(quality))
	}
	if handle == 0 {
		return nil
	}
	defer func() {
		select {
		case workers <- handle:
		default:
			api.free.Call(handle)
		}
	}()
	bound, _, _ := api.bound.Call(handle, uintptr(len(src)))
	dst := make([]byte, int(bound)+6)
	proc := api.whole
	if continuation {
		proc = api.segment
	}
	size, _, _ := proc.Call(handle, uintptr(unsafe.Pointer(&src[0])), uintptr(len(src)), uintptr(unsafe.Pointer(&dst[0])), uintptr(len(dst)))
	runtime.KeepAlive(src)
	runtime.KeepAlive(dst)
	if size == 0 {
		return nil
	}
	// Короткая копия не удерживает буфер размером с несжатый вход в очереди результатов.
	return append([]byte(nil), dst[:size]...)
}
