// Объединяет короткие чтения декодера в крупные записи. Проверка CRC
// и прогресс учитывают только байты, принятые выходным файлом.
package unpack

import (
	"hash/crc32"
	"io"
)

type blockReader struct{ input io.Reader }

// Read возвращает вместе с данными исходную ошибку проверки потока.
func (r blockReader) Read(b []byte) (int, error) { return readBlock(r.input, b) }

type entryWriter struct {
	out      io.Writer
	verify   bool
	crc      uint32
	progress func(int)
}

// Write учитывает неполную запись и передаёт ошибку диска вызывающему коду.
func (w *entryWriter) Write(b []byte) (int, error) {
	n, err := w.out.Write(b)
	if n > 0 {
		if w.verify {
			w.crc = crc32.Update(w.crc, crc32.IEEETable, b[:n])
		}
		if w.progress != nil {
			w.progress(n)
		}
	}
	return n, err
}
