// Объединяет чтения заголовков и данных соседних записей больших ZIP.
// Поток и проверку CRC по-прежнему ведёт archive/zip. Кэш принадлежит одному архиву.
package unpack

import (
	"archive/zip"
	"io"
	"os"
	"runtime"
	"sync"
)

const zipPageBytes = 64 << 10

type zipPage struct {
	mu    sync.Mutex
	start int64
	data  []byte
}

// Блоки выделяются по требованию, максимум 4 МиБ на архив. Первое чтение
// центрального каталога проходит напрямую, пока неизвестно число записей.
type zipSource struct {
	file  *os.File
	pages []zipPage
}

// На двух CPU одновременное заполнение страниц и запись на NVMe
// дороже прямого чтения. Сохраняем потоковый путь и для небольших ZIP.
func bufferedZIP() bool { return runtime.GOOS == "windows" && runtime.GOMAXPROCS(0) > 2 }

func openZIPSource(path string) (*zip.Reader, io.Closer, error) {
	if !bufferedZIP() {
		z, err := zip.OpenReader(path)
		if err != nil {
			return nil, nil, err
		}
		return &z.Reader, z, nil
	}
	return openPagedZIP(path, 64)
}

// OpenComparisonZIP открывает ZIP для сверки записей без извлечения.
// Число страниц учитывает одновременное чтение соседних записей.
// При успехе вызывающий код обязан закрыть возвращённый дескриптор.
func OpenComparisonZIP(path string) (*zip.Reader, io.Closer, error) {
	return openPagedZIP(path, 2*min(8, runtime.GOMAXPROCS(0)))
}

func openPagedZIP(path string, pages int) (*zip.Reader, io.Closer, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, nil, err
	}
	info, err := f.Stat()
	if err != nil {
		f.Close()
		return nil, nil, err
	}
	src := &zipSource{file: f}
	z, err := zip.NewReader(src, info.Size())
	if err != nil {
		f.Close()
		return nil, nil, err
	}
	if len(z.File) >= 4096 && info.Size()/int64(len(z.File)) <= 32<<10 {
		src.pages = make([]zipPage, pages)
	}
	return z, f, nil
}

// ReadAt обслуживает короткие запросы из страниц. Для крупных последовательных
// чтений не занимаем кэш и не копируем через дополнительный буфер.
func (s *zipSource) ReadAt(p []byte, off int64) (int, error) {
	if len(s.pages) == 0 || off < 0 || len(p) >= zipPageBytes/2 {
		return s.file.ReadAt(p, off)
	}
	n := 0
	for n < len(p) {
		page := &s.pages[(off/zipPageBytes)%int64(len(s.pages))]
		got, err := page.read(s.file, p[n:], off)
		n += got
		if err != nil {
			return n, err
		}
		off += int64(got)
	}
	return n, nil
}

func (page *zipPage) read(f *os.File, p []byte, off int64) (int, error) {
	page.mu.Lock()
	defer page.mu.Unlock()
	start := off - off%zipPageBytes
	if page.data == nil || page.start != start {
		if page.data == nil {
			page.data = make([]byte, zipPageBytes)
		}
		n, err := f.ReadAt(page.data[:cap(page.data)], start)
		if err != nil && err != io.EOF {
			page.data = nil
			return 0, err
		}
		page.data = page.data[:n]
		page.start = start
	}
	pos := int(off - start)
	if pos >= len(page.data) {
		return 0, io.EOF
	}
	return copy(p, page.data[pos:]), nil
}
