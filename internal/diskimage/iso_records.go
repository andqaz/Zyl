// Кодирует дескрипторы томов, таблицы путей и записи каталогов по ECMA-119.
// Числовые поля каталога дублируются в прямом и обратном порядке байтов.
package diskimage

import (
	"encoding/binary"
	"time"
)

var le = binary.LittleEndian
var be = binary.BigEndian

func both16(p []byte, n uint16) { le.PutUint16(p, n); be.PutUint16(p[2:], n) }
func both32(p []byte, n uint32) { le.PutUint32(p, n); be.PutUint32(p[4:], n) }

func record(p []byte, id []byte, loc, length uint32, flags byte, stamp time.Time) {
	p[0] = byte(len(p))
	both32(p[2:], loc)
	both32(p[10:], length)
	t := stamp.UTC()
	p[18] = byte(max(1900, min(2155, t.Year())) - 1900)
	p[19], p[20], p[21], p[22], p[23] = byte(t.Month()), byte(t.Day()), byte(t.Hour()), byte(t.Minute()), byte(t.Second())
	p[25] = flags
	both16(p[28:], 1)
	p[32] = byte(len(id))
	copy(p[33:], id)
}

func directoryRecords(dir *imageEntry, tree int, out []byte) uint32 {
	position := uint32(0)
	add := func(e *imageEntry, id []byte, loc, size uint32, flags byte) {
		n := uint32((33 + len(id) + 1) &^ 1)
		if position%sector+n > sector {
			position += sector - position%sector
		}
		if out != nil {
			record(out[position:position+n], id, loc, size, flags, e.info.ModTime())
		}
		position += n
	}
	add(dir, []byte{0}, dir.dirs[tree], dir.sizes[tree], 2)
	add(dir.parent, []byte{1}, dir.parent.dirs[tree], dir.parent.sizes[tree], 2)
	for _, e := range dir.sorted[tree] {
		id := e.names[tree]
		if e.info.IsDir() {
			add(e, id, e.dirs[tree], e.sizes[tree], 2)
			continue
		}
		loc, left := e.data, e.info.Size()
		for left > maxExtent {
			add(e, id, loc, maxExtent, 128)
			loc += maxExtent / sector
			left -= maxExtent
		}
		add(e, id, loc, uint32(left), 0)
	}
	return (position + sector - 1) &^ (sector - 1)
}

func descriptor(plan *isoPlan, tree int) []byte {
	p := make([]byte, sector)
	p[0] = byte(tree + 1)
	copy(p[1:], "CD001")
	p[6] = 1
	for i := 8; i < 72; i++ {
		p[i] = ' '
	}
	copy(p[40:], "ZYL")
	if tree == 1 {
		for i := 8; i < 72; i += 2 {
			p[i] = 0
		}
		copy(p[40:], []byte{0, 'Z', 0, 'Y', 0, 'L'})
		copy(p[88:], "%/E")
	}
	both32(p[80:], plan.sectors)
	both16(p[120:], 1)
	both16(p[124:], 1)
	both16(p[128:], sector)
	both32(p[132:], plan.tableSize[tree])
	le.PutUint32(p[140:], plan.table[tree][0])
	be.PutUint32(p[148:], plan.table[tree][1])
	root := plan.dirs[0]
	record(p[156:190], []byte{0}, root.dirs[tree], root.sizes[tree], 2, root.info.ModTime())
	for _, offset := range []int{813, 830, 847, 864} {
		copy(p[offset:], "0000000000000000")
	}
	p[881] = 1
	return p
}

func pathTable(plan *isoPlan, tree int, order binary.ByteOrder) []byte {
	data := make([]byte, blocks(int64(plan.tableSize[tree]))*sector)
	p := data
	for _, dir := range plan.ordered[tree] {
		id := dir.names[tree]
		if dir.index[tree] == 1 {
			id = []byte{0}
		}
		p[0] = byte(len(id))
		order.PutUint32(p[2:], dir.dirs[tree])
		order.PutUint16(p[6:], dir.parent.index[tree])
		copy(p[8:], id)
		p = p[8+len(id)+len(id)%2:]
	}
	return data
}
