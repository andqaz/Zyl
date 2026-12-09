// Читает индекс Microsoft Cabinet независимо от метода сжатия. Потоки данных
// открываются отдельно от каталога, чтобы просмотр не декодировал содержимое.
package cab

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"os"
	"strings"
	"time"
	"unicode/utf8"
)

// ErrUnsupported передаёт многотомные наборы и специальные варианты штатному декодеру.
var ErrUnsupported = errors.New("для варианта CAB требуется полный декодер")

// File описывает запись CFFILE и диапазон её байтов в распакованной папке.
type File struct {
	Name         string
	Size, Offset uint32
	Group        int
	Modified     time.Time
	ReadOnly     bool
}

// Group описывает независимый поток данных и его метод сжатия.
type Group struct {
	start          int64
	blocks, Method int
}

// Archive владеет открытым файлом и таблицами для просмотра и распаковки.
type Archive struct {
	*os.File
	Files  []File
	Groups []Group
	end    int64
	extra  int
}

// Open проверяет таблицы заголовков и имена. Вызывающая сторона закрывает архив после чтения.
func Open(path string) (*Archive, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	a := &Archive{File: f}
	if err = a.readIndex(); err != nil {
		f.Close()
		return nil, err
	}
	return a, nil
}

func (a *Archive) readIndex() error {
	var h [36]byte
	if _, e := io.ReadFull(a.File, h[:]); e != nil {
		return e
	}
	if string(h[:4]) != "MSCF" || h[25] != 1 {
		return fmt.Errorf("неверный заголовок CAB")
	}
	stat, e := a.Stat()
	if e != nil {
		return e
	}
	a.end = int64(le.Uint32(h[8:]))
	table := int64(le.Uint32(h[16:]))
	if a.end > stat.Size() || table < 36 || table > a.end {
		return io.ErrUnexpectedEOF
	}
	groups, count := int(le.Uint16(h[26:])), int(le.Uint16(h[28:]))
	// Короткий заголовок не должен приводить к выделению памяти по ложным счётчикам.
	if int64(count)*17 > a.end-table || int64(groups)*8 > table-36 {
		return io.ErrUnexpectedEOF
	}
	a.Files = make([]File, 0, count)
	a.Groups = make([]Group, 0, groups)
	flags := le.Uint16(h[30:])
	if flags & ^uint16(4) != 0 {
		return ErrUnsupported
	}
	gr := bufio.NewReader(io.NewSectionReader(a.File, 36, table-36))
	var pad int
	if flags&4 != 0 {
		var opt [4]byte
		if _, e = io.ReadFull(gr, opt[:]); e != nil {
			return e
		}
		pad = int(opt[2])
		a.extra = int(opt[3])
		if _, e = gr.Discard(int(le.Uint16(opt[:]))); e != nil {
			return e
		}
	}
	for range groups {
		var row [8]byte
		if _, e = io.ReadFull(gr, row[:]); e != nil {
			return e
		}
		g := Group{int64(le.Uint32(row[:])), int(le.Uint16(row[4:])), int(le.Uint16(row[6:]))}
		if g.start > a.end {
			return io.ErrUnexpectedEOF
		}
		a.Groups = append(a.Groups, g)
		if _, e = gr.Discard(pad); e != nil {
			return e
		}
	}
	r := bufio.NewReader(io.NewSectionReader(a.File, table, a.end-table))
	for range count {
		var row [16]byte
		if _, e = io.ReadFull(r, row[:]); e != nil {
			return e
		}
		var raw []byte
		for {
			part, err := r.ReadSlice(0)
			if len(part)+len(raw) > 65536 {
				return fmt.Errorf("слишком длинное имя CAB")
			}
			raw = append(raw, part...)
			if err == nil {
				break
			}
			if err != bufio.ErrBufferFull {
				return err
			}
		}
		raw = raw[:len(raw)-1]
		if !utf8.Valid(raw) {
			return ErrUnsupported
		}
		i := int(le.Uint16(row[8:]))
		if i >= groups {
			return ErrUnsupported
		}
		day, clock := le.Uint16(row[10:]), le.Uint16(row[12:])
		var t time.Time
		if day != 0 {
			t = time.Date(int(day>>9)+1980, time.Month(day>>5&15), int(day&31), int(clock>>11), int(clock>>5&63), int(clock&31)*2, 0, time.Local)
		}
		a.Files = append(a.Files, File{strings.ReplaceAll(string(raw), "\\", "/"), le.Uint32(row[:]), le.Uint32(row[4:]), i, t, le.Uint16(row[14:])&1 != 0})
	}
	return nil
}
