// Параллельный Deflate для крупных файлов. Блоки формируют единый стандартный поток ZIP.
package fastzip

import (
	"bytes"
	"io"

	"github.com/klauspost/compress/flate"
)

const blockSize = 1 << 20

type compressedBlock struct {
	key     contentKey
	indexed bool
	// Сжатый фрагмент, готовый для присоединения к общему потоку.
	data []byte
	// Ошибка кодирования этого фрагмента переходит к писателю в порядке входных блоков.
	err error
}
type blockWriter struct {
	// Приёмник готового потока одной ZIP-записи.
	output io.Writer
	// Повторно использует результат кодирования одинаковых входных блоков.
	cache *contentCache
	// Верхняя граница числа одновременно ожидающих блоков.
	workers int
	// Уровень Deflate одинаков для всех фрагментов файла.
	level int
	// Неполный входной блок между последовательными вызовами Write.
	buffer []byte
	// Входные блоки повторно используются между файлами одной операции.
	buffers chan []byte
	// Каналы расположены в порядке входных данных.
	pending []chan compressedBlock
}

func (b *blockWriter) Write(data []byte) (int, error) {
	// Начальная длина нужна для контракта io.Writer при частичной записи.
	total := len(data)
	for len(data) > 0 {
		if b.buffer == nil {
			select {
			case b.buffer = <-b.buffers:
			default:
				b.buffer = make([]byte, 0, blockSize)
			}
		}
		// За раз копируется столько, сколько осталось в текущем блоке.
		n := min(blockSize-len(b.buffer), len(data))
		b.buffer = append(b.buffer, data[:n]...)
		data = data[n:]
		if len(b.buffer) == blockSize {
			// Ошибка предыдущего блока может проявиться при передаче следующего.
			if err := b.submit(); err != nil {
				return total - len(data), err
			}
		}
	}
	return total, nil
}

func (b *blockWriter) submit() error {
	// Следующий блок уже прочитан параллельно с кодированием предыдущего.
	// Перед запуском нового кодировщика освобождаем место в очереди.
	if len(b.pending) >= b.workers {
		if err := b.drain(); err != nil {
			return err
		}
	}
	// Передаём текущий буфер работнику целиком. Следующий Write выделит отдельную память.
	chunk := b.buffer
	b.buffer = nil
	// Один слот позволяет работнику отдать результат, пока писатель ждёт предыдущий блок.
	done := make(chan compressedBlock, 1)
	b.pending = append(b.pending, done)
	go func() {
		// Кодировщик возвращает независимый результат. Сырой блок можно
		// вернуть после последнего чтения, даже если писатель завершился с ошибкой.
		defer func() {
			select {
			case b.buffers <- chunk[:0]:
			default:
			}
		}()
		if nativeAvailable() {
			// Байты продолжающего сегмента можно сразу поместить в очередь писателя.
			block := compressedBlock{}
			if b.cache != nil && b.cache.history != nil && len(chunk) >= historyMinimum {
				block.key = historyKey(chunk, true)
				block.indexed = true
				block.data = b.cache.encodeKey(chunk, b.level, block.key)
			} else {
				block.data = b.cache.encode(chunk, b.level, true)
			}
			if block.data != nil {
				done <- block
				return
			}
		}
		// Отдельный буфер работника сохраняет результат до очереди этого блока.
		var encoded bytes.Buffer
		// Пул соответствует уровню Deflate конкретного писателя.
		encoders := pools[b.level]
		if encoders == nil {
			encoders = pools[1]
		}
		// Контекст возвращается в пул после отсоединения от выходного буфера.
		w := encoders.Get().(*flate.Writer)
		w.Reset(&encoded)
		// Ошибку кодирования передаём писателю вместе с результатом блока.
		_, err := w.Write(chunk)
		// Sync Flush заканчивает нефинальный блок на границе байта. Следующий кодировщик начинает с пустой историей.
		if err == nil {
			err = w.Flush()
		}
		w.Reset(io.Discard)
		encoders.Put(w)
		done <- compressedBlock{data: encoded.Bytes(), err: err}
	}()
	return nil
}

func (b *blockWriter) drain() error {
	// Для общего потока Deflate порядок блоков определяется входом, а не временем завершения работников.
	block := <-b.pending[0]
	b.pending = b.pending[1:]
	if block.err != nil {
		return block.err
	}
	// Отказ конечного писателя нельзя скрыть успешным сжатием блока.
	_, err := b.output.Write(block.data)
	if err == nil && block.indexed {
		return b.cache.history.remember(block.key, block.data)
	}
	return err
}

func (b *blockWriter) Close() error {
	if len(b.buffer) > 0 {
		// Ошибка предыдущего блока может проявиться при передаче следующего.
		if err := b.submit(); err != nil {
			return err
		}
	}
	for len(b.pending) > 0 {
		// Закрытие писателя проверяет каждый оставшийся результат.
		if err := b.drain(); err != nil {
			return err
		}
	}
	// Финальный пустой stored-блок RFC 1951 завершает последовательность Deflate-блоков.
	_, err := b.output.Write([]byte{1, 0, 0, 255, 255})
	return err
}
