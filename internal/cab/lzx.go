// Узкий профиль стандартного LZX для длинного точного повтора за пределами окна
// Deflate. Поиск ограничен по числу проб, а каждый выбранный матч проверяется
// побайтно. Остальные данные кодируются обычным MSZIP.
package cab

import (
	"bytes"
	"io"
	"math/bits"
)

type longMatch struct{ start, end, distance int }

func findLongMatch(p []byte) longMatch {
	var best longMatch
	// Редкие якоря ограничивают цену проб на уже сжатых файлах. Пропуск
	// совпадения влияет только на выбор кодека, но не на восстановление данных.
	for i := 0; i+256+32 < len(p); i += max(blockSize, len(p)/8) {
		k := bytes.Index(p[i+256:], p[i:i+32])
		if k < 0 {
			continue
		}
		j := i + 256 + k
		d := j - i
		left, right := j, j+32
		for left > d && p[left-1] == p[left-d-1] {
			left--
		}
		for right < len(p) && p[right] == p[right-d] {
			right++
		}
		if right-left > best.end-best.start {
			best = longMatch{left, right, d}
		}
		if right == len(p) && left == d {
			break
		}
	}
	return best
}

type lzxBits struct {
	bytes.Buffer
	word uint16
	used int
}

func (w *lzxBits) put(v, n int) {
	for i := n - 1; i >= 0; i-- {
		w.word = w.word<<1 | uint16(v>>i&1)
		w.used++
		if w.used == 16 {
			w.WriteByte(byte(w.word))
			w.WriteByte(byte(w.word >> 8))
			w.word = 0
			w.used = 0
		}
	}
}

func (w *lzxBits) align() {
	if w.used != 0 {
		w.put(0, 16-w.used)
	}
}

func (w *lzxBits) pre(symbol int) {
	if symbol < 12 {
		w.put(symbol, 4)
	} else {
		w.put(24+symbol-12, 5)
	}
}

// Длины канонических деревьев передаются как изменения относительно нулевой таблицы.
func (w *lzxBits) tree(lengths []byte) {
	for i := range 20 {
		if i < 12 {
			w.put(4, 4)
		} else {
			w.put(5, 4)
		}
	}
	for i := 0; i < len(lengths); {
		run := 1
		for i+run < len(lengths) && lengths[i+run] == lengths[i] {
			run++
		}
		if lengths[i] == 0 && run >= 4 {
			if run >= 20 {
				run = min(51, run)
				w.pre(18)
				w.put(run-20, 5)
			} else {
				w.pre(17)
				w.put(run-4, 4)
			}
		} else if lengths[i] != 0 && run >= 4 {
			run = min(5, run)
			w.pre(19)
			w.put(run-4, 1)
			w.pre(17 - int(lengths[i]))
		} else {
			run = 1
			w.pre((17 - int(lengths[i])) % 17)
		}
		i += run
	}
}

func (w *lzxBits) matchHeader(n, window int) {
	w.put(1, 3)
	w.put(n, 24)
	slots := window * 2
	if window == 20 {
		slots = 42
	} else if window == 21 {
		slots = 50
	}
	var main [400]byte
	copy(main[:], []byte{3, 4, 4, 4, 4, 4, 4, 1})
	w.tree(make([]byte, 256))
	w.tree(main[:slots*8])
	var lens [249]byte
	for i := range lens {
		lens[i] = 9
	}
	for i := range 8 {
		lens[i] = 8
	}
	lens[248] = 1
	w.tree(lens[:])
}

func (w *lzxBits) matches(n int) {
	for n > 0 {
		length := min(257, n)
		if n-length == 1 {
			length--
		}
		if length >= 9 {
			w.put(0, 1)
			v := length - 9
			switch {
			case v == 248:
				w.put(0, 1)
			case v < 8:
				w.put(128+v, 8)
			default:
				w.put(272+v-8, 9)
			}
		} else if length == 2 {
			w.put(4, 3)
		} else {
			w.put(10+length-3, 4)
		}
		n -= length
	}
}

func (w *lzxBits) rawHeader(n, distance int) {
	w.put(3, 3)
	w.put(n, 24)
	if w.used == 0 {
		w.put(0, 16)
	} else {
		w.align()
	}
	var reps [12]byte
	le.PutUint32(reps[:], uint32(distance))
	le.PutUint32(reps[4:], 1)
	le.PutUint32(reps[8:], 1)
	w.Write(reps[:])
}

func (s *folderEncoder) longFolder(dest io.Writer, p []byte, m longMatch) error {
	if blockSize-m.start%blockSize == 1 {
		m.start++
	}
	if m.end%blockSize == 1 {
		m.end--
	}
	window := max(15, bits.Len(uint(m.distance+2)))
	s.method = uint16(window<<8 | 3)
	w := &s.frame
	for frame := 0; frame < len(p); frame += blockSize {
		end := min(len(p), frame+blockSize)
		w.Reset()
		if frame == 0 {
			w.put(0, 1)
		}
		for pos := frame; pos < end; {
			switch {
			case pos < m.start:
				if pos == 0 {
					w.rawHeader(m.start, m.distance)
				}
				next := min(end, m.start)
				w.Write(p[pos:next])
				pos = next
				if pos == m.start && m.start%2 != 0 {
					w.WriteByte(0)
				}
			case pos < m.end:
				if pos == m.start {
					w.matchHeader(m.end-m.start, window)
				}
				next := min(end, m.end)
				w.matches(next - pos)
				pos = next
			default:
				if pos == m.end {
					w.rawHeader(len(p)-pos, m.distance)
				}
				w.Write(p[pos:end])
				pos = end
				if pos == len(p) && (len(p)-m.end)%2 != 0 {
					w.WriteByte(0)
				}
			}
		}
		w.align()
		if err := s.dataBlock(dest, w.Bytes(), end-frame); err != nil {
			return err
		}
	}
	return nil
}
