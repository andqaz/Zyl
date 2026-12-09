// Записывает заранее рассчитанный ISO одним последовательным проходом.
// Данные файлов читаются ограниченным буфером, а изменения размера источника
// прерывают создание до публикации готового образа.
package diskimage

import (
	"bufio"
	"io"
)

type progressWriter struct {
	out         io.Writer
	done, total int64
	last        int
	report      func(int)
}

func (p *progressWriter) Write(data []byte) (int, error) {
	n, err := p.out.Write(data)
	p.done += int64(n)
	if p.total > 0 {
		percent := min(99, int(float64(p.done)*100/float64(p.total)))
		if percent > p.last {
			p.report(percent)
			p.last = percent
		}
	}
	return n, err
}

func writeISO(source string, out io.Writer, workers int, report func(int)) error {
	plan, err := planISO(source)
	if err != nil {
		return err
	}
	if report != nil {
		out = &progressWriter{out: out, total: int64(plan.sectors) * sector, report: report}
	}
	w := bufio.NewWriterSize(out, 256*1024)
	zero := make([]byte, 16*sector)
	w.Write(zero)
	w.Write(descriptor(plan, 0))
	w.Write(descriptor(plan, 1))
	end := make([]byte, sector)
	copy(end, []byte{255, 'C', 'D', '0', '0', '1', 1})
	w.Write(end)
	for tree := 0; tree < 2; tree++ {
		w.Write(pathTable(plan, tree, le))
		w.Write(pathTable(plan, tree, be))
		for _, dir := range plan.dirs {
			p := make([]byte, dir.sizes[tree])
			directoryRecords(dir, tree, p)
			if _, err := w.Write(p); err != nil {
				return err
			}
		}
	}
	if err := writeExtents(w, plan.files, workers); err != nil {
		return err
	}
	return w.Flush()
}
