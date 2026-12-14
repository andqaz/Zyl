// Обходит источники ZIP в лексикографическом порядке. На Windows использует
// метаданные перечисления без отдельного открытия каждого файла, на Unix
// хранит только имена и получает FileInfo при посещении записи.
package fastzip

import (
	"cmp"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"slices"
)

const sourceBatch = 4096

func walkSources(root string, visit filepath.WalkFunc) error {
	if runtime.GOOS != "windows" {
		return filepath.Walk(root, visit)
	}
	info, err := os.Lstat(root)
	if err != nil {
		return err
	}
	return walkSource(root, info, visit)
}

func walkSource(path string, info fs.FileInfo, visit filepath.WalkFunc) error {
	if err := visit(path, info, nil); err != nil || !info.IsDir() {
		return err
	}
	first, count, ordered, err := inspectDirectory(path)
	if err != nil {
		return err
	}
	if !ordered {
		// На FAT, сетевых ресурсах и при смешанном регистре диапазоны могут
		// пересекаться. Решение о полной сортировке принимаем до первой записи.
		entries, err := os.ReadDir(path)
		if err != nil {
			return err
		}
		for _, entry := range entries {
			child, err := entry.Info()
			if err != nil {
				return err
			}
			if err := walkSource(filepath.Join(path, entry.Name()), child, visit); err != nil {
				return err
			}
		}
		return nil
	}
	if first != nil {
		return visitBatch(path, first, visit)
	}
	return walkBatches(path, count, visit)
}

// inspectDirectory возвращает отсортированное содержимое небольшой папки.
// Для большой проверяет границы остальных порций по одним именам.
func inspectDirectory(path string) ([]fs.FileInfo, int, bool, error) {
	dir, err := os.Open(path)
	if err != nil {
		return nil, 0, false, err
	}
	defer dir.Close()
	first, err := dir.Readdir(sourceBatch)
	if err != nil && err != io.EOF {
		return nil, 0, false, err
	}
	sortBatch(first)
	count := len(first)
	if count < sourceBatch {
		return first, count, true, nil
	}
	last := first[count-1].Name()
	for {
		names, err := dir.Readdirnames(sourceBatch)
		if err != nil && err != io.EOF {
			return nil, 0, false, err
		}
		if len(names) == 0 {
			if count == sourceBatch {
				return first, count, true, nil
			}
			return nil, count, true, nil
		}
		high, ok := batchBoundary(last, names)
		if !ok {
			return nil, 0, false, nil
		}
		last = high
		count += len(names)
	}
}

// batchBoundary разрешает перестановки внутри порции, но исключает
// пересечение с уже проверенными именами.
func batchBoundary(last string, names []string) (string, bool) {
	high := last
	for _, name := range names {
		if name <= last {
			return "", false
		}
		high = max(name, high)
	}
	return high, true
}

func sortBatch(entries []fs.FileInfo) {
	slices.SortFunc(entries, func(a, b fs.FileInfo) int { return cmp.Compare(a.Name(), b.Name()) })
}

func visitBatch(path string, entries []fs.FileInfo, visit filepath.WalkFunc) error {
	for i, child := range entries {
		entries[i] = nil
		if err := walkSource(filepath.Join(path, child.Name()), child, visit); err != nil {
			return err
		}
	}
	return nil
}

// walkBatches повторно проверяет порядок и число записей. При изменении
// границ после начала записи нельзя повторять уже опубликованные имена.
func walkBatches(path string, count int, visit filepath.WalkFunc) error {
	dir, err := os.Open(path)
	if err != nil {
		return err
	}
	defer dir.Close()
	last := ""
	for {
		entries, err := dir.Readdir(sourceBatch)
		if err != nil && err != io.EOF {
			return err
		}
		if len(entries) == 0 && count == 0 {
			return nil
		}
		sortBatch(entries)
		if len(entries) == 0 || len(entries) > count || entries[0].Name() <= last {
			return fmt.Errorf("содержимое папки изменилось при упаковке: %s", path)
		}
		last = entries[len(entries)-1].Name()
		count -= len(entries)
		if err := visitBatch(path, entries, visit); err != nil {
			return err
		}
	}
}
