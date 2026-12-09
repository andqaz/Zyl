// Перекрывает задержки открытия мелких файлов ограниченным пакетом чтений.
// Порядок записи задаёт таблица экстентов; большой файл идёт прямо в образ.
package diskimage

import (
	"fmt"
	"io"
	"os"
	"sync"
)

const readWindow = 128 << 10

func readExtent(e *imageEntry, buf []byte, w io.Writer) error {
	f, err := os.Open(e.source)
	if err != nil {
		return err
	}
	defer f.Close()
	left := e.info.Size()
	for {
		want := min(int64(len(buf)), left+1)
		n, err := io.ReadFull(f, buf[:want])
		if err != nil && err != io.EOF && err != io.ErrUnexpectedEOF {
			return err
		}
		if int64(n) > left || (err != nil && int64(n) != left) {
			return fmt.Errorf("размер файла изменился: %s", e.source)
		}
		if w != nil && n != 0 {
			if _, err := w.Write(buf[:n]); err != nil {
				return err
			}
		}
		left -= int64(n)
		if err != nil {
			return nil
		}
	}
}

func writeExtents(w io.Writer, files []*imageEntry, workers int) error {
	const slots = 8
	if workers <= 0 || workers > slots {
		workers = slots
	}
	var buffers [slots][]byte
	var errors [slots]error
	zero := make([]byte, sector)
	for len(files) > 0 {
		count := 0
		var group sync.WaitGroup
		for count < len(files) && count < workers && files[count].info.Size() < readWindow {
			i := count
			if buffers[i] == nil {
				buffers[i] = make([]byte, readWindow)
			}
			group.Go(func() { errors[i] = readExtent(files[i], buffers[i], nil) })
			count++
		}
		group.Wait()
		if count == 0 {
			if buffers[0] == nil {
				buffers[0] = make([]byte, readWindow)
			}
			if err := readExtent(files[0], buffers[0], w); err != nil {
				return err
			}
			count = 1
		}
		for i, e := range files[:count] {
			n := e.info.Size()
			if n < readWindow {
				if errors[i] != nil {
					return errors[i]
				}
				if _, err := w.Write(buffers[i][:n]); err != nil {
					return err
				}
			}
			if _, err := w.Write(zero[:(sector-n%sector)%sector]); err != nil {
				return err
			}
		}
		files = files[count:]
	}
	return nil
}
