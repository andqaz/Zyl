// Декодирует CFDATA по одному блоку. Для MSZIP сохраняется окно последних
// 32 КиБ, включая историю из предыдущих блоков сторонних архиваторов.
package cab

import (
	"bufio"
	"bytes"
	"compress/flate"
	"fmt"
	"io"
)

type blockReader struct {
	input               *bufio.Reader
	left, method, extra int
	decoder             io.ReadCloser
	packed              [65535]byte
	plain, history      [blockSize]byte
	hist                int
	pending             []byte
}

// Stream открывает независимый поток папки. Для LZX и Quantum возвращает ErrUnsupported.
func (a *Archive) Stream(index int) (io.ReadCloser, error) {
	if index < 0 || index >= len(a.Groups) {
		return nil, fmt.Errorf("нет папки CAB с индексом %d", index)
	}
	g := a.Groups[index]
	if g.Method != 0 && g.Method != 1 {
		return nil, ErrUnsupported
	}
	return &blockReader{input: bufio.NewReaderSize(io.NewSectionReader(a.File, g.start, a.end-g.start), 64<<10), left: g.blocks, method: g.Method, extra: a.extra}, nil
}

func (b *blockReader) Close() error {
	if b.decoder != nil {
		return b.decoder.Close()
	}
	return nil
}

func (b *blockReader) Read(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	if len(b.pending) == 0 {
		if b.left == 0 {
			return 0, io.EOF
		}
		if err := b.next(); err != nil {
			return 0, err
		}
		b.left--
	}
	n := copy(p, b.pending)
	b.pending = b.pending[n:]
	return n, nil
}

func (b *blockReader) next() error {
	var h [8]byte
	if _, err := io.ReadFull(b.input, h[:]); err != nil {
		return err
	}
	n, size := int(le.Uint16(h[4:])), int(le.Uint16(h[6:]))
	if size == 0 || size > blockSize {
		return fmt.Errorf("недопустимый размер CFDATA")
	}
	// Зарезервированные данные участвуют в контрольной сумме заголовка.
	var header [259]byte
	copy(header[:], h[4:])
	if _, err := io.ReadFull(b.input, header[4:4+b.extra]); err != nil {
		return err
	}
	data := b.packed[:n]
	if _, err := io.ReadFull(b.input, data); err != nil {
		return err
	}
	if want := le.Uint32(h[:]); want != 0 && want != checksum(data)^checksum(header[:4+b.extra]) {
		return fmt.Errorf("контрольная сумма CFDATA не совпадает")
	}
	if b.method == 0 {
		if n != size {
			return fmt.Errorf("длина несжатого блока CAB")
		}
		b.pending = data
		return nil
	}
	if n < 2 || string(data[:2]) != "CK" {
		return fmt.Errorf("неверная сигнатура MSZIP")
	}
	src := bytes.NewReader(data[2:])
	if b.decoder == nil {
		b.decoder = flate.NewReaderDict(src, b.history[:b.hist])
	} else if err := b.decoder.(flate.Resetter).Reset(src, b.history[:b.hist]); err != nil {
		return err
	}
	out := b.plain[:size]
	if _, err := io.ReadFull(b.decoder, out); err != nil {
		return err
	}
	var tail [1]byte
	if n, err := b.decoder.Read(tail[:]); n != 0 || err != io.EOF {
		return fmt.Errorf("неверная длина потока MSZIP: %v", err)
	}
	keep := min(b.hist, blockSize-size)
	copy(b.history[:keep], b.history[b.hist-keep:b.hist])
	copy(b.history[keep:], out)
	b.hist = keep + size
	b.pending = out
	return nil
}
