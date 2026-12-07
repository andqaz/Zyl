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
	// Один замок защищает карту, очередь вытеснения и счётчик занятой памяти.
	mu sync.Mutex
	// Готовые сжатые блоки после публикации доступны только для чтения.
	data map[contentKey][]byte
	// Очередь вытеснения хранит ключи от самого старого к самому новому.
	order []contentKey
	// Суммарная длина сжатых буферов в карте.
	bytes int
}

func (c *contentCache) encode(src []byte, level int, continuation bool) []byte {
	if c == nil || len(src) < 65536 {
		return nativeEncode(src, level, continuation)
	}
	// Признак продолжения входит в ключ вместе с хешем исходных байтов.
	key := contentKey{sha256.Sum256(src), continuation}
	c.mu.Lock()
	// Срез остаётся пригодным для чтения, даже если запись позже вытеснят из карты.
	hit := c.data[key]
	c.mu.Unlock()
	if hit != nil {
		return hit
	}
	// Сжимаем вне блокировки. Второй поиск под замком учитывает результат параллельного работника.
	encoded := nativeEncode(src, level, continuation)
	if encoded == nil {
		return nil
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	if hit = c.data[key]; hit != nil {
		return hit
	}
	for len(c.order) > 0 && (len(c.order) >= 1024 || c.bytes+len(encoded) > 48<<20) {
		// Ограничения по памяти и числу записей обслуживает одна очередь вытеснения.
		oldest := c.order[0]
		c.order = c.order[1:]
		c.bytes -= len(c.data[oldest])
		delete(c.data, oldest)
	}
	if c.data == nil {
		c.data = make(map[contentKey][]byte)
	}
	c.order = append(c.order, key)
	c.data[key] = encoded
	c.bytes += len(encoded)
	return encoded
}
