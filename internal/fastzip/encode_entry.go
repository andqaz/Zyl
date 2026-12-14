// Разбивает крупную запись в памяти на несколько последовательных частей Deflate.
// Внутри записи используются только свободные слоты общего бюджета упаковки.
package fastzip

import (
	"bytes"
	"sync"
)

const entryChunkSize = 2 << 20

func encodeEntry(cache *contentCache, data []byte, level int, slots chan struct{}) []byte {
	if len(data) < 2*entryChunkSize {
		return cache.encode(data, level, false)
	}
	// Короткий хвост остаётся в последнем сегменте: отдельное дерево кодов
	// для нескольких байтов не окупается и потребовало бы запасного кодировщика.
	const minTail = 64 << 10
	count := (len(data) + entryChunkSize - minTail) / entryChunkSize
	parts := make([][]byte, count)
	var workers sync.WaitGroup
	compress := func(i int) {
		end := (i + 1) * entryChunkSize
		if i+1 == count {
			end = len(data)
		}
		block := data[i*entryChunkSize : end]
		parts[i] = cache.encode(block, level, i+1 < len(parts))
	}
	for i := range parts {
		// Текущий работник уже занимает слот и самостоятельно кодирует последнюю часть.
		if i+1 < len(parts) {
			select {
			case slots <- struct{}{}:
				workers.Go(func() {
					defer func() { <-slots }()
					compress(i)
				})
				continue
			default:
			}
		}
		compress(i)
	}
	workers.Wait()
	for _, part := range parts {
		if part == nil {
			return cache.encode(data, level, false)
		}
	}
	return bytes.Join(parts, nil)
}
