// Конвейер для больших записей. Декодер заполняет следующий буфер, пока
// вызывающий поток записывает предыдущий. Память ограничена двумя блоками.
package unpack

import (
	"io"
	"sync"
)

const pipelineBlockSize = 1 << 20

var pipelineBuffers = sync.Pool{New: func() any { return new([pipelineBlockSize]byte) }}

// readBlock объединяет короткие чтения Deflate в одну запись на диск.
// Ошибка CRC может прийти вместе с последними байтами полного блока.
func readBlock(in io.Reader, block []byte) (int, error) {
	filled := 0
	for filled < len(block) {
		n, err := in.Read(block[filled:])
		filled += n
		if err != nil {
			return filled, err
		}
	}
	return filled, nil
}

func pipelineCopy(out io.Writer, in io.Reader) (int64, error) {
	available := make(chan []byte, 2)
	for range cap(available) {
		buffer := pipelineBuffers.Get().(*[pipelineBlockSize]byte)
		// Отложенный возврат выполнится после остановки читателя ниже,
		// в том числе при неполной записи и ошибках проверки CRC.
		defer pipelineBuffers.Put(buffer)
		available <- buffer[:]
	}
	ready := make(chan []byte, 1)
	stop := make(chan struct{})
	var readErr error
	finished := make(chan struct{})
	go func() {
		defer close(finished)
		defer close(ready)
		for {
			var block []byte
			select {
			case <-stop:
				return
			case block = <-available:
			}
			n, err := readBlock(in, block)
			if n > 0 {
				select {
				case ready <- block[:n]:
				case <-stop:
					return
				}
			}
			if err != nil {
				if err != io.EOF {
					readErr = err
				}
				return
			}
		}
	}()
	// Даже при ошибке диска читатель должен завершиться до закрытия файла архива.
	defer func() { close(stop); <-finished }()
	var total int64
	for block := range ready {
		n, err := out.Write(block)
		total += int64(n)
		if err != nil {
			return total, err
		}
		if n != len(block) {
			return total, io.ErrShortWrite
		}
		available <- block[:cap(block)]
	}
	return total, readErr
}
