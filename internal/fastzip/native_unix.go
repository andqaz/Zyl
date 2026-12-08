//go:build (darwin || linux) && cgo && zyl_native

// Обёртка статически скомпонованного libdeflate. Независимые работники используют
// тот же профиль качества и формат продолжения потока, что и версия Windows.
package fastzip

/*
#include "libdeflate.h"
*/
import "C"
import "unsafe"

var nativeCompressors = map[int]chan *C.struct_libdeflate_compressor{6: make(chan *C.struct_libdeflate_compressor, 8), 8: make(chan *C.struct_libdeflate_compressor, 8), 10: make(chan *C.struct_libdeflate_compressor, 8), 12: make(chan *C.struct_libdeflate_compressor, 8)}

func nativeAvailable() bool { return true }
func nativeEncode(src []byte, level int, continuation bool) []byte {
	if len(src) < 64 {
		return nil
	}
	quality := 6
	if level == 5 {
		quality = 8
		if len(src) >= 64<<10 {
			quality = 10
		}
	} else if level == 9 {
		quality = 12
	}
	pool := nativeCompressors[quality]
	var c *C.struct_libdeflate_compressor
	select {
	case c = <-pool:
	default:
		c = C.libdeflate_alloc_compressor(C.int(quality))
	}
	if c == nil {
		return nil
	}
	defer func() {
		select {
		case pool <- c:
		default:
			C.libdeflate_free_compressor(c)
		}
	}()
	n := C.size_t(len(src))
	out := make([]byte, int(C.libdeflate_deflate_compress_bound(c, n))+6)
	in, buf := unsafe.Pointer(&src[0]), unsafe.Pointer(&out[0])
	var size C.size_t
	if continuation {
		size = C.zyl_deflate_segment(c, in, n, buf, C.size_t(len(out)))
	} else {
		size = C.libdeflate_deflate_compress(c, in, n, buf, C.size_t(len(out)))
	}
	if size == 0 {
		return nil
	}
	return append([]byte(nil), out[:size]...)
}
