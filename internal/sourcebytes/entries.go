// Переносимый обход одного каталога для подсчёта размеров. Также используется
// для файловых систем Windows без пакетного чтения метаданных.
package sourcebytes

import (
	"io"
	"os"
	"path/filepath"
)

func scanEntries(path string) (int64, []string, error) {
	dir, err := os.Open(path)
	if err != nil {
		return 0, nil, err
	}
	defer dir.Close()
	var bytes int64
	var dirs []string
	// Порядок суммирования не важен. Читаем порциями без сортировки
	// и строим полный путь только для каталогов, которые предстоит открыть.
	const batchSize = 256
	for {
		entries, err := dir.ReadDir(batchSize)
		for _, entry := range entries {
			if entry.IsDir() {
				dirs = append(dirs, filepath.Join(path, entry.Name()))
				continue
			}
			if !entry.Type().IsRegular() {
				continue
			}
			info, err := entry.Info()
			if err != nil {
				return 0, nil, err
			}
			bytes += info.Size()
		}
		if err == io.EOF {
			return bytes, dirs, nil
		}
		if err != nil {
			return 0, nil, err
		}
	}
}
