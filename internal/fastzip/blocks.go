// Параллельный Deflate для крупных файлов. Блоки формируют единый стандартный поток ZIP.
package fastzip

import (
	"bytes"
	"io"

	"github.com/klauspost/compress/flate"
)

const blockSize = 1 << 20

type compressedBlock struct {
	data []byte
	err  error
}
type blockWriter struct {
	output  io.Writer
	cache   *contentCache
	workers int
	level   int
	buffer  []byte
	pending []chan compressedBlock
}

func (b *blockWriter) Write(data []byte) (int, error) {
	total := len(data)
	for len(data) > 0 {
		if b.buffer == nil {
			b.buffer = make([]byte, 0, blockSize)
		}
		n := min(blockSize-len(b.buffer), len(data))
		b.buffer = append(b.buffer, data[:n]...)
		data = data[n:]
		if len(b.buffer) == blockSize {
			if err := b.submit(); err != nil {
				return total - len(data), err
			}
		}
	}
	return total, nil
}

func (b *blockWriter) submit() error {
	// Передаём текущий буфер работнику целиком. Следующий Write выделит отдельную память.
	chunk := b.buffer
	b.buffer = nil
	// Один слот позволяет работнику отдать результат, пока писатель ждёт предыдущий блок.
	done := make(chan compressedBlock, 1)
	b.pending = append(b.pending, done)
	go func() {
		if nativeAvailable() {
			if data := b.cache.encode(chunk, b.level, true); data != nil {
				done <- compressedBlock{data, nil}
				return
			}
		}
		var encoded bytes.Buffer
		encoders := pools[b.level]
		if encoders == nil {
			encoders = pools[1]
		}
		w := encoders.Get().(*flate.Writer)
		w.Reset(&encoded)
		_, err := w.Write(chunk)
		// Sync Flush заканчивает нефинальный блок на границе байта. Следующий кодировщик начинает с пустой историей.
		if err == nil {
			err = w.Flush()
		}
		w.Reset(io.Discard)
		encoders.Put(w)
		done <- compressedBlock{encoded.Bytes(), err}
	}()
	if len(b.pending) >= b.workers {
		return b.drain()
	}
	return nil
}

func (b *blockWriter) drain() error {
	// Для общего потока Deflate порядок блоков определяется входом, а не временем завершения работников.
	block := <-b.pending[0]
	b.pending = b.pending[1:]
	if block.err != nil {
		return block.err
	}
	_, err := b.output.Write(block.data)
	return err
}

func (b *blockWriter) Close() error {
	if len(b.buffer) > 0 {
		if err := b.submit(); err != nil {
			return err
		}
	}
	for len(b.pending) > 0 {
		if err := b.drain(); err != nil {
			return err
		}
	}
	// Финальный пустой stored-блок RFC 1951 завершает последовательность Deflate-блоков.
	_, err := b.output.Write([]byte{1, 0, 0, 255, 255})
	return err
}
