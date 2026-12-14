// Повторно использует сжатое содержимое идентичных файлов и блоков внутри одной операции ZIP.
package fastzip

import (
	"crypto/sha256"
	"sync"
)

type contentKey struct {
	// Отпечаток несжатых байтов. Кэш живёт только в пределах одной упаковки.
	digest [32]byte
	// У продолжающего и завершающего блока разное представление даже при одинаковых входных данных.
	continuation bool
}
type contentCache struct {
	small   smallCache
	scratch chan *entryScratch
	history *archiveHistory
	budget  int
	// Один замок защищает карту, очередь вытеснения и счётчик занятой памяти.
	mu sync.Mutex
	// Готовые сжатые блоки после публикации доступны только для чтения.
	data map[contentKey][]byte
	// Только один работник кодирует одинаковый блок, остальные ждут его результат.
	pending map[contentKey]*encoding
	// Очередь вытеснения хранит ключи от самого старого к самому новому.
	order []contentKey
	// Суммарная длина сжатых буферов в карте.
	bytes int
}

type encoding struct {
	done chan struct{}
	data []byte
}

func (c *contentCache) encode(src []byte, level int, continuation bool) []byte {
	if c == nil || len(src) < 65536 {
		return nativeEncode(src, level, continuation)
	}
	// Признак продолжения входит в ключ вместе с хешем исходных байтов.
	return c.encodeKey(src, level, contentKey{sha256.Sum256(src), continuation})
}

// Ключ также нужен писателю для записи позиции блока; здесь используем уже
// вычисленный отпечаток. Попадание в память не требует чтения с диска.
func (c *contentCache) encodeKey(src []byte, level int, key contentKey) []byte {
	c.mu.Lock()
	// Срез остаётся пригодным для чтения, даже если запись позже вытеснят из карты.
	if hit := c.data[key]; hit != nil {
		c.mu.Unlock()
		return hit
	}
	if current := c.pending[key]; current != nil {
		c.mu.Unlock()
		<-current.done
		return current.data
	}
	if c.pending == nil {
		c.pending = make(map[contentKey]*encoding)
	}
	current := &encoding{done: make(chan struct{})}
	c.pending[key] = current
	c.mu.Unlock()

	var encoded []byte
	if c.history != nil && len(src) >= historyMinimum {
		encoded = c.history.read(key)
	}
	if encoded == nil {
		encoded = nativeEncode(src, level, key.continuation)
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	current.data = encoded
	delete(c.pending, key)
	close(current.done)
	if encoded == nil {
		return nil
	}
	if cap(encoded) > c.budget {
		return encoded
	}
	for len(c.order) > 0 && (len(c.order) >= 1024 || c.bytes+cap(encoded) > c.budget) {
		// Ограничения по памяти и числу записей обслуживает одна очередь вытеснения.
		oldest := c.order[0]
		c.order = c.order[1:]
		c.bytes -= cap(c.data[oldest])
		delete(c.data, oldest)
	}
	if c.data == nil {
		c.data = make(map[contentKey][]byte)
	}
	c.order = append(c.order, key)
	c.data[key] = encoded
	c.bytes += cap(encoded)
	return encoded
}

// EncodeDeflateBlock кодирует самостоятельный блок для MSZIP. При отсутствии
// нативного кодека возвращает nil, чтобы контейнер выбрал переносимый Deflate.
func EncodeDeflateBlock(data, scratch []byte, level int) []byte {
	return nativeEncodeInto(data, level, false, scratch)
}
