// На остальных платформах каталог использует зарегистрированный потоковый Deflate.
//go:build !windows

package unpack

import "archive/zip"

type zipBuffers struct{}

func newZIPBuffers() *zipBuffers                           { return &zipBuffers{} }
func (*zipBuffers) configureInflate(_ *zip.File, _ *entry) {}

func (*zipBuffers) zipDecoder(_ []*zip.File, fallback zip.Decompressor) zip.Decompressor {
	return fallback
}

func (*zipBuffers) writeLimit(int) int { return 0 }
