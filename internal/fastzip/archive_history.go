// Индекс уже записанных диапазонов ZIP. Хранит только позиции и контрольные
// суммы. Работники читают прежний результат Deflate, писатель продолжает запись.
package fastzip

import (
	"archive/zip"
	"crypto/sha256"
	"hash/crc32"
	"io"
	"os"
	"sync"
)

const historyMinimum = 256 << 10

// Верхняя граница числа смещений сохраняет небольшой индекс и для многотерабайтовых архивов.
const maxHistoryRanges = 16 << 10

type archiveRange struct {
	offset int64
	length int
	crc    uint32
}

type archiveHistory struct {
	file   *os.File
	writer *zip.Writer
	mu     sync.RWMutex
	ranges map[contentKey]archiveRange
}

func newHistory(file *os.File, writer *zip.Writer) *archiveHistory {
	if file == nil {
		return nil
	}
	info, err := file.Stat()
	if err != nil || !info.Mode().IsRegular() {
		return nil
	}
	return &archiveHistory{file: file, writer: writer, ranges: make(map[contentKey]archiveRange)}
}

func historyKey(src []byte, continuation bool) contentKey {
	return contentKey{sha256.Sum256(src), continuation}
}

func (h *archiveHistory) read(key contentKey) []byte {
	h.mu.RLock()
	region, ok := h.ranges[key]
	h.mu.RUnlock()
	if !ok {
		return nil
	}
	result := make([]byte, region.length)
	if _, err := h.file.ReadAt(result, region.offset); err != nil || crc32.ChecksumIEEE(result) != region.crc {
		return nil
	}
	return result
}

// Только последовательный ZIP-писатель знает точную позицию конца блока.
// При отказе Flush ошибку записи обязательно возвращаем вызывающему коду.
func (h *archiveHistory) remember(key contentKey, data []byte) error {
	// При закрытии порции последние байты ещё находятся в буфере каталога.
	if h.writer == nil {
		return nil
	}
	h.mu.RLock()
	_, exists := h.ranges[key]
	full := len(h.ranges) >= maxHistoryRanges
	h.mu.RUnlock()
	if exists || full {
		return nil
	}
	if err := h.writer.Flush(); err != nil {
		return err
	}
	end, err := h.file.Seek(0, io.SeekCurrent)
	if err != nil {
		return nil
	}
	region := archiveRange{end - int64(len(data)), len(data), crc32.ChecksumIEEE(data)}
	h.mu.Lock()
	h.ranges[key] = region
	h.mu.Unlock()
	return nil
}
