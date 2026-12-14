// Проверяет укрупнение записей в файл, передачу ошибок и совместный подсчёт
// прогресса и CRC при коротких чтениях потокового декодера.
package unpack

import (
	"archive/zip"
	"bytes"
	"errors"
	"hash/crc32"
	"io"
	"testing"
)

// chunkSource воспроизводит мелкие порции данных с ошибкой на последней порции.
type chunkSource struct{ left int }

func (r *chunkSource) Read(p []byte) (int, error) {
	n := min(r.left, len(p), 4096)
	clear(p[:n])
	r.left -= n
	if r.left == 0 {
		return n, zip.ErrChecksum
	}
	return n, nil
}

// TestBatchReadCRC проверяет, что короткие чтения не теряют последнюю ошибку.
func TestBatchReadCRC(t *testing.T) {
	const size = 512 << 10
	var dest bytes.Buffer
	writes, total := 0, 0
	w := entryWriter{out: &dest, verify: true, progress: func(n int) { writes++; total += n }}
	n, err := copyEntry(&w, &chunkSource{size}, size)
	if !errors.Is(err, zip.ErrChecksum) || n != size || total != size || writes != 2 || dest.Len() != size || w.crc != crc32.ChecksumIEEE(dest.Bytes()) {
		t.Fatalf("байт %d, прогресс %d, записей %d, ошибка %v", n, total, writes, err)
	}
}

// TestPartialWriteProgress проверяет учёт фактически принятых данных.
func TestPartialWriteProgress(t *testing.T) {
	total := 0
	w := entryWriter{out: shortWriter{}, verify: true, progress: func(n int) { total += n }}
	data := []byte("1234")
	n, err := copyEntry(&w, bytes.NewReader(data), 4)
	if !errors.Is(err, io.ErrShortWrite) || n != 3 || total != 3 || w.crc != crc32.ChecksumIEEE(data[:3]) {
		t.Fatalf("байт %d, прогресс %d, ошибка %v", n, total, err)
	}
}

// TestSmallCopyBoundary проверяет передачу последних байтов, прогресс
// и ошибку контрольной суммы по обе стороны границы малого буфера.
func TestSmallCopyBoundary(t *testing.T) {
	for _, size := range []int{1, smallCopySize - 1, smallCopySize, smallCopySize + 1} {
		var dest bytes.Buffer
		total := 0
		w := entryWriter{out: &dest, verify: true, progress: func(n int) { total += n }}
		n, err := copyEntry(&w, &chunkSource{size}, uint64(size))
		if !errors.Is(err, zip.ErrChecksum) || n != int64(size) || total != size || dest.Len() != size || w.crc != crc32.ChecksumIEEE(dest.Bytes()) {
			t.Fatalf("размер %d, записано %d, прогресс %d, ошибка %v", size, n, total, err)
		}
	}
}
