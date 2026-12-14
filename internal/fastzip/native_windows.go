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

// alloc и free управляют контекстом работника, bound задаёт размер буфера, whole и segment различаются способом завершения потока. Верхнюю границу результата даёт сама библиотека.
type deflateFunctions struct{ alloc, free, bound, whole, segment *windows.Proc }

// Загрузка DLL и поиск всех экспортов выполняются один раз на процесс.
var loadDeflate = sync.OnceValue(func() *deflateFunctions {
	// Абсолютный путь приложения определяет доверенный каталог поставляемой DLL.
	exe, err := os.Executable()
	if err != nil {
		return nil
	}
	// Модуль остаётся загруженным, пока его функции доступны кодировщикам.
	dll, err := windows.LoadDLL(filepath.Join(filepath.Dir(exe), "zyl-deflate.dll"))
	if err != nil {
		return nil
	}
	// Таблица нативных вызовов считается готовой после разрешения всех экспортов.
	var api deflateFunctions
	for _, export := range []struct {
		// Точное имя экспорта в таблице PE.
		name string
		// Адрес поля таблицы, в которое записывается найденная процедура.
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
var nativeWorkers = map[int]chan uintptr{6: make(chan uintptr, 8), 8: make(chan uintptr, 8), 10: make(chan uintptr, 8), 12: make(chan uintptr, 8)}

func nativeAvailable() bool { return loadDeflate() != nil }

func nativeEncode(src []byte, level int, continuation bool) []byte {
	if level == 5 && continuation && len(src) == blockSize && uniformBytes(src) {
		if sparseMatches(src) {
			return storedSegment(src)
		}
		// При признаках повторов сохраняем прежнюю пробу быстрым кодеком.
		if trial := nativeEncodeInto(src, 1, true, nil); len(trial) >= len(src) {
			return trial
		}
	}
	return nativeEncodeInto(src, level, continuation, nil)
}

func nativeEncodeInto(src []byte, level int, continuation bool, scratch []byte) []byte {
	// Таблица нативных вызовов считается готовой после разрешения всех экспортов.
	api := loadDeflate()
	if api == nil || len(src) < 64 {
		return nil
	}
	// Профиль libdeflate выбирается по запрошенному уровню и размеру входа.
	quality := 6
	if level == 5 {
		quality = 8
		if len(src) >= 64<<10 {
			quality = 10
		}
	} else if level == 9 {
		quality = 12
	}
	// Одним контекстом сжатия в данный момент владеет один работник.
	var handle uintptr
	// Пул хранит освобождённые контексты одного профиля качества.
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
	// Верхнюю границу результата даёт сама библиотека.
	bound, _, _ := api.bound.Call(handle, uintptr(len(src)))
	// Выход имеет запас под завершение сегмента.
	dst := scratch
	if len(dst) == 0 {
		dst = make([]byte, int(bound)+6)
	}
	// Для внутреннего сегмента и целой записи применяются разные точки входа.
	proc := api.whole
	if continuation {
		proc = api.segment
	}
	// Ноль означает, что нативный путь не вернул готовый блок.
	size, _, _ := proc.Call(handle, uintptr(unsafe.Pointer(&src[0])), uintptr(len(src)), uintptr(unsafe.Pointer(&dst[0])), uintptr(len(dst)))
	runtime.KeepAlive(src)
	runtime.KeepAlive(dst)
	if size == 0 {
		return nil
	}
	// Короткая копия не удерживает буфер размером с несжатый вход в очереди результатов.
	if scratch != nil || (continuation && size >= uintptr(len(src))) {
		return dst[:size]
	}
	return append([]byte(nil), dst[:size]...)
}
