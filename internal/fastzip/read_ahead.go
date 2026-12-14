// Предварительное чтение крупных файлов ZIP. Один читатель сохраняет
// последовательный доступ, а писатель возвращает буферы после передачи в Deflate.
package fastzip

import "io"

type streamRead struct {
	buf *[blockSize]byte
	n   int
	err error
}

// Один набор обслуживает последовательные файлы операции. Писатель
// возвращает каждый блок даже в случае неудачной записи.
type readBuffers chan *[blockSize]byte

func newReadBuffers(depth int) readBuffers {
	if depth <= 0 {
		return nil
	}
	// У писателя один блок, читатель может опередить его на depth блоков.
	available := make(readBuffers, depth+1)
	for range cap(available) {
		available <- new([blockSize]byte)
	}
	return available
}

func (available readBuffers) copyAhead(dst io.Writer, src io.Reader) (int64, error) {
	ready := make(chan streamRead, cap(available)-1)
	stop := make(chan struct{})
	go func() {
		defer close(ready)
		for {
			buf := <-available
			select {
			case <-stop:
				available <- buf
				return
			default:
			}
			n, err := src.Read(buf[:])
			if n == 0 && err == nil {
				err = io.ErrNoProgress
			}
			ready <- streamRead{buf, n, err}
			if err != nil {
				return
			}
		}
	}()
	var written int64
	var failure error
	for part := range ready {
		// При ошибке дожидаемся читателя до закрытия исходного файла.
		if failure == nil {
			if part.n > 0 {
				n, err := dst.Write(part.buf[:part.n])
				written += int64(n)
				failure = err
				if failure == nil && n != part.n {
					failure = io.ErrShortWrite
				}
			}
			if failure == nil && part.err != io.EOF {
				failure = part.err
			}
			if failure != nil {
				close(stop)
			}
		}
		available <- part.buf
	}
	return written, failure
}
