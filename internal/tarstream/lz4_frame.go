// Проверяет границы современных кадров LZ4 перед декодированием. Конец файла
// допустим между кадрами, но внутри блока или контрольной суммы означает обрыв.
package tarstream

import (
	"bufio"
	"encoding/binary"
	"errors"
	"io"
)

// Поля заголовка и блока заданы форматом LZ4 Frame v1.
const (
	lz4FrameMagic       = 0x184d2204
	lz4SkipMagic        = 0x184d2a50
	lz4SkipMask         = 0xfffffff0
	lz4BlockLengthMask  = 0x7fffffff
	lz4ContentChecksum  = 1 << 2
	lz4ContentSize      = 1 << 3
	lz4BlockChecksum    = 1 << 4
	lz4ReservedOrDictID = 3
)

type lz4FrameInput struct {
	src                *bufio.Reader
	remaining          int64
	inFrame, seenFrame bool
	flags              byte
}

func (r *lz4FrameInput) Read(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	if r.remaining == 0 {
		head, err := r.src.Peek(4)
		if err != nil {
			if errors.Is(err, io.EOF) && (len(head) != 0 || r.inFrame || !r.seenFrame) {
				return 0, io.ErrUnexpectedEOF
			}
			return 0, err
		}
		word := binary.LittleEndian.Uint32(head)
		if r.inFrame {
			r.remaining = 4 + int64(word&lz4BlockLengthMask)
			if word == 0 {
				r.inFrame = false
				if r.flags&lz4ContentChecksum != 0 {
					r.remaining += 4
				}
			} else if r.flags&lz4BlockChecksum != 0 {
				r.remaining += 4
			}
		} else if word&lz4SkipMask == lz4SkipMagic {
			head, err = r.src.Peek(8)
			if err != nil {
				return 0, requiredLZ4Data(err)
			}
			r.remaining = 8 + int64(binary.LittleEndian.Uint32(head[4:]))
		} else {
			if word != lz4FrameMagic {
				return 0, errors.New("ожидается кадр LZ4 Frame")
			}
			head, err = r.src.Peek(6)
			if err != nil {
				return 0, requiredLZ4Data(err)
			}
			r.flags = head[4]
			if r.flags>>6 != 1 || r.flags&lz4ReservedOrDictID != 0 {
				return 0, errors.New("неподдерживаемые флаги кадра LZ4")
			}
			r.remaining = 7
			if r.flags&lz4ContentSize != 0 {
				r.remaining += 8
			}
			r.inFrame, r.seenFrame = true, true
		}
	}
	n, err := r.src.Read(p[:min(int64(len(p)), r.remaining)])
	r.remaining -= int64(n)
	if err != nil && r.remaining != 0 {
		err = requiredLZ4Data(err)
	}
	return n, err
}

func requiredLZ4Data(err error) error {
	if errors.Is(err, io.EOF) {
		return io.ErrUnexpectedEOF
	}
	return err
}
