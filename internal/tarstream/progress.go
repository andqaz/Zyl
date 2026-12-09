// Измеряет фактически переданные байты. Перечень источников для знаменателя строится только при включённом прогрессе.
package tarstream

import (
	"io"
	"io/fs"
	"os"
	"path/filepath"
)

// fileProgressReader отмечает конечный файловый ввод для потокового нативного декодера.
type fileProgressReader struct{ io.Reader }

type byteProgress struct {
	total, done int64
	last        int
	report      func(int)
}

func (p *byteProgress) Write(data []byte) (int, error) {
	p.done += int64(len(data))
	if p.total > 0 {
		percent := min(99, int(float64(p.done)/float64(p.total)*100))
		if percent > p.last {
			p.last = percent
			p.report(percent)
		}
	}
	return len(data), nil
}

func packProgress(source string, report func(int)) (*byteProgress, error) {
	if report == nil {
		return nil, nil
	}
	p := &byteProgress{report: report}
	err := filepath.WalkDir(source, func(_ string, d fs.DirEntry, err error) error {
		if err != nil || !d.Type().IsRegular() {
			return err
		}
		info, err := d.Info()
		if err == nil {
			p.total += info.Size()
		}
		return err
	})
	return p, err
}

// ExtractFile открывает архив, при необходимости сообщает долю считанных байтов, и проверяет его до возврата.
func ExtractFile(path, dest string, workers int, report func(int)) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	var input io.Reader = f
	if report != nil {
		info, err := f.Stat()
		if err != nil {
			return err
		}
		input = fileProgressReader{io.TeeReader(f, &byteProgress{total: info.Size(), report: report})}
	}
	return Extract(input, dest, Format(path), workers)
}
