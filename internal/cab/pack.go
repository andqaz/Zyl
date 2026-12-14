// Записывает стандартный CAB версии 1.3. Заголовки папок уточняются после сжатия.
// Ограниченная группа работников сохраняет порядок независимых потоков в выходном файле.
package cab

import (
	"bufio"
	"bytes"
	"compress/flate"
	"fmt"
	"io"
	"os"
	"runtime"
	"sync"
	"zyl/internal/fastzip"
	"zyl/internal/fileprogress"
)

const bufferedFolder = 1 << 20

// Pack создаёт CAB из обычного файла или дерева. Выходом служит новый временный файл вызывающей стороны.
func Pack(source string, out *os.File, workers, level int, progress func(int)) error {
	return PackWithOptions(source, out, workers, level, progress, false)
}

// PackWithOptions выполняет Pack с явным разрешением пропускать пустые
// каталоги, которые невозможно представить в CAB. Ошибки чтения возвращаются.
func PackWithOptions(source string, out *os.File, workers, level int, progress func(int), skipEmpty bool) error {
	groups, table, err := plan(source, skipEmpty)
	if err != nil {
		return err
	}
	var total int64
	count := 0
	for _, g := range groups {
		total += g.size
		count += len(g.files)
	}
	hdr := make([]byte, 36+8*len(groups))
	copy(hdr, "MSCF")
	le.PutUint32(hdr[16:], uint32(len(hdr)))
	hdr[24] = 3
	hdr[25] = 1
	le.PutUint16(hdr[26:], uint16(len(groups)))
	le.PutUint16(hdr[28:], uint16(count))
	if _, err = out.Write(hdr); err != nil {
		return err
	}
	if _, err = out.Write(table); err != nil {
		return err
	}
	pos := int64(len(hdr) + len(table))
	var done int64
	if workers == 0 {
		workers = runtime.GOMAXPROCS(0)
	}
	workers = min(6, max(1, workers))
	slots := make([]folderEncoder, workers)
	writer := bufio.NewWriterSize(out, 128<<10)
	for start := 0; start < len(groups); {
		n := min(workers, len(groups)-start)
		if groups[start].size > blockSize {
			n = min(2, n)
		}
		for i := 0; i < n; i++ {
			if groups[start+i].size > bufferedFolder {
				if i == 0 {
					n = 1
				} else {
					n = i
				}
				break
			}
		}
		var wg sync.WaitGroup
		for i := range n {
			wg.Go(func() {
				s := &slots[i]
				s.output.Reset()
				var dest io.Writer = &s.output
				if groups[start+i].size > bufferedFolder {
					dest = writer
				}
				s.err = s.encode(groups[start+i], dest, level)
			})
		}
		wg.Wait()
		for i := range n {
			s := &slots[i]
			g := groups[start+i]
			if s.err != nil {
				return s.err
			}
			row := hdr[36+(start+i)*8:]
			le.PutUint32(row, uint32(pos))
			le.PutUint16(row[4:], uint16((g.size+blockSize-1)/blockSize))
			le.PutUint16(row[6:], s.method)
			if g.size <= bufferedFolder {
				if _, err = writer.Write(s.output.Bytes()); err != nil {
					return err
				}
			}
			pos += s.written
			if pos > 0x7fffffff {
				return fmt.Errorf("CAB превышает 2 ГиБ")
			}
			done += g.size
			if progress != nil && total > 0 {
				progress(int(done * 99 / total))
			}
		}
		start += n
	}
	if err = writer.Flush(); err != nil {
		return err
	}
	le.PutUint32(hdr[8:], uint32(pos))
	_, err = out.WriteAt(hdr, 0)
	return err
}

type folderEncoder struct {
	frame              lzxBits
	scratch            [blockSize + 512]byte
	input              []byte
	output, compressed bytes.Buffer
	compressor         *flate.Writer
	block              [blockSize]byte
	written            int64
	method             uint16
	err                error
}

func (s *folderEncoder) encode(g folder, dest io.Writer, level int) error {
	s.method = 1
	s.written = 0
	if g.size > blockSize && g.size <= bufferedFolder && len(g.files) == 1 {
		fileprogress.Current(g.files[0].path)
		f, err := os.Open(g.files[0].path)
		if err != nil {
			return err
		}
		if cap(s.input) < int(g.size)+1 {
			s.input = make([]byte, int(g.size)+1)
		}
		p := s.input[:g.size+1]
		n, err := io.ReadFull(f, p)
		f.Close()
		if err != io.ErrUnexpectedEOF || int64(n) != g.size {
			return fmt.Errorf("изменился размер файла: %s", g.files[0].path)
		}
		p = p[:n]
		m := findLongMatch(p)
		if m.end-m.start >= max(2048, len(p)/4) {
			if err := s.longFolder(io.Discard, p, m); err != nil {
				return err
			}
			limit := s.written
			s.method = 1
			s.written = 0
			// Пробе MSZIP достаточно превысить длину LZX. Сравнение размеров
			// не требует сохранять в памяти две версии файла.
			if err := s.deflateData(io.Discard, p, level, limit); err != nil {
				return err
			}
			if s.written > limit {
				s.written = 0
				return s.longFolder(dest, p, m)
			}
		}
		s.method = 1
		s.written = 0
		return s.deflateData(dest, p, level, 0)
	}
	var used int
	for _, m := range g.files {
		fileprogress.Current(m.path)
		f, err := os.Open(m.path)
		if err != nil {
			return err
		}
		err = func() error {
			defer f.Close()
			left := int(m.size)
			for left > 0 {
				n := min(left, blockSize-used)
				if _, e := io.ReadFull(f, s.block[used:used+n]); e != nil {
					return e
				}
				left -= n
				used += n
				if used == blockSize {
					if e := s.flushBlock(dest, s.block[:used], g.size == int64(used), level); e != nil {
						return e
					}
					used = 0
				}
			}
			var extra [1]byte
			if n, e := f.Read(extra[:]); n != 0 || e != io.EOF {
				return fmt.Errorf("файл изменился: %s", m.path)
			}
			return nil
		}()
		if err != nil {
			return err
		}
	}
	if used > 0 {
		return s.flushBlock(dest, s.block[:used], g.size == int64(used), level)
	}
	return nil
}

func (s *folderEncoder) deflateData(out io.Writer, p []byte, level int, limit int64) error {
	for len(p) > 0 {
		n := min(blockSize, len(p))
		if err := s.flushBlock(out, p[:n], false, level); err != nil {
			return err
		}
		if limit > 0 && s.written > limit {
			break
		}
		p = p[n:]
	}
	return nil
}

func (s *folderEncoder) flushBlock(w io.Writer, raw []byte, only bool, level int) error {
	n := len(raw)
	s.compressed.Reset()
	s.compressed.WriteString("CK")
	native := fastzip.EncodeDeflateBlock(raw, s.scratch[:], level)
	if len(native) != 0 {
		s.compressed.Write(native)
	} else {
		if s.compressor == nil {
			var err error
			s.compressor, err = flate.NewWriter(&s.compressed, max(5, level))
			if err != nil {
				return err
			}
		} else {
			s.compressor.Reset(&s.compressed)
		}
		if _, err := s.compressor.Write(raw); err != nil {
			return err
		}
		if err := s.compressor.Close(); err != nil {
			return err
		}
	}
	payload := s.compressed.Bytes()
	if only && len(payload) >= n {
		s.method = 0
		payload = raw
	}
	return s.dataBlock(w, payload, n)
}

func (s *folderEncoder) dataBlock(w io.Writer, payload []byte, n int) error {
	var h [8]byte
	le.PutUint16(h[4:], uint16(len(payload)))
	le.PutUint16(h[6:], uint16(n))
	le.PutUint32(h[:], checksum(payload)^le.Uint32(h[4:]))
	if _, err := w.Write(h[:]); err != nil {
		return err
	}
	if _, err := w.Write(payload); err != nil {
		return err
	}
	s.written += int64(8 + len(payload))
	return nil
}

func checksum(data []byte) uint32 {
	var sum, tail uint32
	for len(data) >= 4 {
		sum ^= le.Uint32(data)
		data = data[4:]
	}
	for _, b := range data {
		tail = tail<<8 | uint32(b)
	}
	return sum ^ tail
}
