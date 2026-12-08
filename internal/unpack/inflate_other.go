// На остальных платформах каталог использует зарегистрированный потоковый Deflate.
//go:build !windows

package unpack

import "archive/zip"

func configureInflate(_ *zip.File, _ *entry) {}

func zipDecoder(_ []*zip.File, fallback zip.Decompressor) zip.Decompressor { return fallback }
