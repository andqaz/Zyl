// Группирует соседние ZIP-записи для пула распаковки. Работник сохраняет
// открытый родительский каталог и реже конкурирует за него с другими.
package unpack

import "path"

type zipBatches struct {
	parent string
	bytes  uint64
}

func (b *zipBatches) add(c *catalog, e entry) {
	// Ограничиваем и число файлов, и объём работы. Крупная запись
	// получает свою задачу, плоский каталог распределяется на весь пул.
	const maxFiles = 128
	const maxBytes = 8 << 20
	parent := path.Dir(e.name)
	last := len(c.groups) - 1
	if last < 0 || parent != b.parent || len(c.groups[last]) >= maxFiles ||
		b.bytes >= maxBytes || e.size > maxBytes-b.bytes {
		c.groups = append(c.groups, nil)
		last++
		b.bytes = 0
		b.parent = parent
	}
	c.groups[last] = append(c.groups[last], e)
	b.bytes += e.size
}
