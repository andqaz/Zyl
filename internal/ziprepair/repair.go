// Восстановление ZIP в новый файл. После проверки локальных записей переносит
// исходные сжатые данные и строит новый центральный каталог без изменения оригинала.
package ziprepair

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"zyl/internal/publish"
)

// Result учитывает найденные локальные заголовки. Полностью утраченные
// заголовки не попадают в статистику.
type Result struct {
	Recovered, Skipped int
}

// Recover сохраняет проверенные записи ZIP по свободному пути target.
// При ошибке возвращает промежуточную статистику без публикации файла.
// report получает целые проценты сканирования или может быть nil.
func Recover(source, target string, report func(int)) (Result, error) {
	var result Result
	if !strings.EqualFold(filepath.Ext(target), ".zip") {
		return result, errors.New("ожидается новый файл .zip")
	}
	if _, err := os.Lstat(target); err == nil {
		return result, os.ErrExist
	} else if !os.IsNotExist(err) {
		return result, err
	}
	f, err := os.Open(source)
	if err != nil {
		return result, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return result, err
	}
	if !info.Mode().IsRegular() {
		return result, errors.New("ожидается обычный файл")
	}
	tmp, err := os.CreateTemp(filepath.Dir(target), ".zyl-repair-*")
	if err != nil {
		return result, err
	}
	defer os.Remove(tmp.Name())
	s := scanner{file: f, size: info.Size(), block: make([]byte, 128<<10)}
	out := zip.NewWriter(tmp)
	result, err = s.copyRecords(out, report)
	if err = errors.Join(err, out.Close(), tmp.Close()); err != nil {
		return result, err
	}
	if result.Recovered == 0 {
		return result, fmt.Errorf("не найдено целых записей ZIP (пропущено %d)", result.Skipped)
	}
	current, err := f.Stat()
	if err != nil {
		return result, err
	}
	if current.Size() != info.Size() || !current.ModTime().Equal(info.ModTime()) {
		return result, errors.New("исходный архив изменился")
	}
	if err = publish.Move(tmp.Name(), target); err != nil {
		return result, err
	}
	if report != nil {
		report(100)
	}
	return result, nil
}

func (s *scanner) copyRecords(out *zip.Writer, report func(int)) (Result, error) {
	var result Result
	last := -1
	for pos := int64(0); pos < s.size && s.readErr == nil; {
		at := s.find(pos, local)
		if at < 0 {
			break
		}
		if percent := int(float64(at) * 100 / float64(s.size)); report != nil && percent != last {
			report(percent)
			last = percent
		}
		r, ok := s.header(at)
		end := int64(-1)
		if ok {
			end = s.verify(&r)
		}
		if end < 0 || (strings.HasSuffix(r.header.Name, "/") && r.header.UncompressedSize64 != 0) {
			result.Skipped++
			pos = at + 1
			continue
		}
		if strings.HasSuffix(r.header.Name, "/") {
			r.header.Method = zip.Store
			r.header.CompressedSize64 = 0
		}
		dest, err := out.CreateRaw(&r.header)
		if err != nil {
			return result, err
		}
		if _, err = io.CopyN(dest, s.section(r.data), int64(r.header.CompressedSize64)); err != nil {
			return result, err
		}
		result.Recovered++
		pos = end
	}
	return result, s.readErr
}
