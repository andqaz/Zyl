// Потоковый Deflate для ZIP. Небольшие записи повторно используют декодер
// и буфер ввода. Большие читаются с диска порциями по 256 КиБ.
package unpack

import (
	"bufio"
	"io"
	"sync"

	"github.com/klauspost/compress/flate"
)

type smallDecoder struct {
	io.ReadCloser
	input *bufio.Reader
}

type decoderLease struct{ *smallDecoder }

var smallInflaters sync.Pool

func streamInflater(input io.Reader) io.ReadCloser {
	if part, ok := input.(*io.SectionReader); ok && part.Size() >= 1<<20 {
		return flate.NewReader(bufio.NewReaderSize(input, 256<<10))
	}
	if cached, ok := smallInflaters.Get().(*smallDecoder); ok {
		cached.input.Reset(input)
		if err := cached.ReadCloser.(flate.Resetter).Reset(cached.input, nil); err == nil {
			return &decoderLease{cached}
		}
	}
	buf := bufio.NewReader(input)
	return &decoderLease{&smallDecoder{flate.NewReader(buf), buf}}
}

func (r *decoderLease) Close() error {
	cached := r.smallDecoder
	if cached == nil {
		return nil
	}
	r.smallDecoder = nil
	err := cached.Close()
	cached.input.Reset(nil)
	if err == nil {
		smallInflaters.Put(cached)
	}
	return err
}
