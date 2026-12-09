// Согласует границы независимых блоков LZ4 с файлами в потоке TAR.
// Проба использует уже прочитанные данные и не меняет порядок или заголовки записей.
package tarstream

import (
	"io"

	"github.com/pierrec/lz4/v4"
)

type lz4MemberWriter struct {
	out             io.Writer
	flush           func() error
	remaining       int64
	probe, separate bool
	sample          [4096]byte
	compressor      lz4.Compressor
}

func (w *lz4MemberWriter) begin(size int64) {
	// Отдельный блок оправдан для данных размером хотя бы с окно совпадений LZ4.
	w.remaining, w.probe, w.separate = size, size >= 64<<10, false
}

func (w *lz4MemberWriter) Write(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	if w.probe {
		w.probe = false
		if len(p) >= len(w.sample) {
			n, err := w.compressor.CompressBlock(p[:len(w.sample)], w.sample[:])
			if err != nil {
				return 0, err
			}
			// Слабо сжимаемый файл иначе может заставить кодек записать соседние
			// заголовки и мелкие файлы в составе несжатого блока.
			w.separate = n == 0 || n >= len(w.sample)*7/8
			if w.separate {
				if err := w.flush(); err != nil {
					return 0, err
				}
			}
		}
	}
	n, err := w.out.Write(p)
	w.remaining -= int64(n)
	if err == nil && w.separate && w.remaining == 0 {
		err = w.flush()
	}
	return n, err
}
