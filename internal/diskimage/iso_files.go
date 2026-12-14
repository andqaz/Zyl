// Перекрывает задержки открытия мелких файлов ограниченным пакетом чтений.
// Порядок записи задаёт таблица экстентов; большой файл идёт прямо в образ.
package diskimage

import (
	"fmt"
	"io"
	"os"
	"sync"
	"zyl/internal/fileprogress"
)

const readWindow = 128 << 10

func readExtent(e *imageEntry, buf []byte, w io.Writer) error {
	fileprogress.Current(e.source)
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

// Слот принадлежит читателю до сигнала ready. Писатель возвращает его
// в очередь только после записи данных и выравнивания по границе сектора.
type extentSlot struct {
	file  *imageEntry
	buf   []byte
	ready chan error
}

func writeExtents(w io.Writer, files []*imageEntry, workers int) error {
	const maxReaders = 8
	if workers <= 0 || workers > maxReaders {
		workers = maxReaders
	}
	workers = min(workers, len(files))
	if workers == 0 {
		return nil
	}

	// Второй набор слотов позволяет читать следующую порцию, пока писатель
	// ждёт медленный файл. Максимум 2 МиБ входных буферов при восьми читателях.
	slots := make([]extentSlot, 2*workers)
	jobs := make(chan *extentSlot, len(slots))
	var group sync.WaitGroup
	for range workers {
		group.Go(func() {
			for slot := range jobs {
				slot.ready <- readExtent(slot.file, slot.buf, nil)
			}
		})
	}
	defer func() { close(jobs); group.Wait() }()
	zero := make([]byte, sector)
	var stream []byte
	next := 0
	for i, e := range files {
		for next < len(files) && next-i < len(slots) {
			file := files[next]
			if file.info.Size() < readWindow {
				slot := &slots[next%len(slots)]
				if slot.buf == nil {
					slot.buf = make([]byte, readWindow)
					// При ошибке записи работник сможет завершиться без получателя.
					slot.ready = make(chan error, 1)
				}
				slot.file = file
				jobs <- slot
			}
			next++
		}
		size := e.info.Size()
		if size < readWindow {
			slot := &slots[i%len(slots)]
			if err := <-slot.ready; err != nil {
				return err
			}
			if _, err := w.Write(slot.buf[:size]); err != nil {
				return err
			}
		} else {
			if stream == nil {
				stream = make([]byte, readWindow)
			}
			if err := readExtent(e, stream, w); err != nil {
				return err
			}
		}
		if pad := (sector - size%sector) % sector; pad != 0 {
			if _, err := w.Write(zero[:pad]); err != nil {
				return err
			}
		}
	}
	return nil
}
