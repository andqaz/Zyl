// Группирует соседние ZIP-записи для пула распаковки. Работник сохраняет
// открытый родительский каталог и реже конкурирует за него с другими.
package unpack

import "path"

type zipBatches struct {
	parent      string
	bytes       uint64
	block       []entry
	start, used int
}

func (b *zipBatches) add(c *catalog, e entry) {
	// Ограничиваем и число файлов, и объём работы. Крупная запись
	// получает свою задачу, плоский каталог распределяется на весь пул.
	const maxFiles = 128
	const maxBytes = 8 << 20
	parent := path.Dir(e.name)
	last := len(c.groups) - 1
	// Храним группы в общем блоке. При исчерпании места начинаем новую
	// группу, чтобы не копировать уже подготовленные записи и их замыкания.
	const blockEntries = 1024
	if b.used == len(b.block) {
		b.block = make([]entry, blockEntries)
		b.used = 0
	}
	if b.used == 0 || parent != b.parent || len(c.groups[last]) >= maxFiles ||
		b.bytes >= maxBytes || e.size > maxBytes-b.bytes {
		c.groups = append(c.groups, nil)
		last++
		b.start = b.used
		b.bytes = 0
		b.parent = parent
	}
	b.block[b.used] = e
	b.used++
	c.groups[last] = b.block[b.start:b.used:b.used]
	b.bytes += e.size
}
