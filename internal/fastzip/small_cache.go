// Кэш частых небольших файлов ZIP. Принимает данные из рабочего буфера
// и возвращает неизменяемый результат Deflate для очереди записи.
package fastzip

import (
	"crypto/sha256"
	"sync/atomic"
)

// Каждая ячейка хранит не более одного результата. Редкие записи
// меняют только подсказку CRC, не вытесняя уже сжатые данные.
type smallCache [256]struct {
	recent atomic.Uint32
	ready  atomic.Pointer[smallBlock]
}

type smallBlock struct {
	digest [32]byte
	data   []byte
}

func (c *smallCache) encode(src []byte, level int, crc uint32, scratch *entryScratch) []byte {
	const minReuseSize = 4 << 10
	const maxEncodedSize = 8 << 10
	var digest [32]byte
	slot := &c[crc%uint32(len(c))]
	candidate := len(src) >= minReuseSize
	if candidate {
		// CRC нужен для ZIP в любом случае. Обязательно подтверждаем повтор
		// полным SHA-256 перед использованием ранее сжатого блока.
		if slot.recent.Load() != crc {
			slot.recent.Store(crc)
			candidate = false
		} else {
			digest = sha256.Sum256(src)
			if hit := slot.ready.Load(); hit != nil && hit.digest == digest {
				return hit.data
			}
		}
	}
	// Очередь переживает возврат буфера работнику.
	block := nativeEncodeInto(src, level, false, scratch.output[:])
	data := append([]byte(nil), block...)
	if candidate && len(data) > 0 && cap(data) <= maxEncodedSize {
		slot.ready.Store(&smallBlock{digest, data})
	}
	return data
}
