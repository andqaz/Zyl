// Для умеренных ZIP-записей декодируем весь Deflate-блок в памяти. Размеры
// ограничены планировщиком, а writeEntry проверяет CRC перед публикацией.
package unpack

import (
	"archive/zip"
	"bytes"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sync"
	"unsafe"

	"golang.org/x/sys/windows"
)

type inflaterAPI struct{ alloc, decode, free *windows.Proc }

var inflater = sync.OnceValue(func() *inflaterAPI {
	exe, err := os.Executable()
	if err != nil {
		return nil
	}
	dll, err := windows.LoadDLL(filepath.Join(filepath.Dir(exe), "zyl-deflate.dll"))
	if err != nil {
		return nil
	}
	a, e1 := dll.FindProc("libdeflate_alloc_decompressor")
	d, e2 := dll.FindProc("libdeflate_deflate_decompress")
	f, e3 := dll.FindProc("libdeflate_free_decompressor")
	if e1 != nil || e2 != nil || e3 != nil {
		dll.Release()
		return nil
	}
	return &inflaterAPI{a, d, f}
})

func (p *zipBuffers) configureInflate(f *zip.File, e *entry) {
	api := inflater()
	if api == nil {
		return
	}
	// Порог writeLimit относится к крупным буферам. Тысячи крохотных
	// записей не должны ограничивать пул по одному большому файлу.
	if f.UncompressedSize64 >= 32<<10 {
		p.bufferedFiles++
		p.largestBuffer = max(p.largestBuffer, int(f.CompressedSize64+f.UncompressedSize64))
	}
	e.checkCRC = true
	e.crc = f.CRC32
	e.open = func() (io.ReadCloser, error) {
		raw, err := f.OpenRaw()
		if err != nil {
			return nil, err
		}
		return api.inflate(p, raw, int(f.CompressedSize64), int(f.UncompressedSize64), f.Open)
	}
}

// inflate передаёт библиотеке точный размер результата. Потоковый резерв нужен
// при нехватке памяти или отказе выделения контекста до чтения входа.
func (api *inflaterAPI) inflate(p *zipBuffers, raw io.Reader, packed, size int, fallback func() (io.ReadCloser, error)) (io.ReadCloser, error) {
	h, _, _ := api.alloc.Call()
	if h == 0 {
		return fallback()
	}
	defer api.free.Call(h)
	buf := p.take(packed + size)
	if buf == nil {
		return fallback()
	}
	src := buf[:packed]
	if _, err := io.ReadFull(raw, src); err != nil {
		p.put(buf)
		return nil, err
	}
	dst := buf[packed : packed+size]
	rc, _, _ := api.decode.Call(h, uintptr(unsafe.Pointer(&src[0])), uintptr(len(src)), uintptr(unsafe.Pointer(&dst[0])), uintptr(len(dst)), 0)
	runtime.KeepAlive(src)
	runtime.KeepAlive(dst)
	if rc != 0 {
		p.put(buf)
		return nil, zip.ErrFormat
	}
	return &inflatedBlock{bytes.NewReader(dst), p, buf}, nil
}
