// Неблокирующий возврат буферов предварительного чтения. Крупные и мелкие
// записи используют разные корзины, чтобы короткие файлы не удерживали мегабайтные массивы.
package tarstream

type readAheadBuffers struct {
	small, medium, quarter, large chan []byte
}

func newReadAheadBuffers(workers int) *readAheadBuffers {
	return &readAheadBuffers{make(chan []byte, workers), make(chan []byte, workers), make(chan []byte, 2), make(chan []byte, 2)}
}

func (p *readAheadBuffers) bucket(size int) (chan []byte, int) {
	// Дополнительный байт помогает заметить рост файла после чтения заголовка.
	switch {
	case size <= (8<<10)+1:
		return p.small, (8 << 10) + 1
	case size <= (64<<10)+1:
		return p.medium, (64 << 10) + 1
	case size <= (256<<10)+1:
		return p.quarter, (256 << 10) + 1
	default:
		return p.large, packReadAheadLimit + 1
	}
}
func (p *readAheadBuffers) take(size int) []byte {
	bucket, capacity := p.bucket(size)
	select {
	case buf := <-bucket:
		return buf[:size]
	default:
		return make([]byte, size, capacity)
	}
}
func (p *readAheadBuffers) put(buf []byte) {
	bucket, _ := p.bucket(cap(buf))
	select {
	case bucket <- buf:
	default:
	}
}
