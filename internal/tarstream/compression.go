// Подбирает поиск совпадений Zstandard для потока TAR по небольшой выборке метаданных.
// Для крупных одиночных файлов остаётся дешёвый поиск, для последовательности небольших
// записей более глубокий поиск использует повторы между соседними файлами.
package tarstream

import (
	"io/fs"
	"path/filepath"

	"github.com/klauspost/compress/zstd"
)

const (
	packReadAheadLimit = 1 << 20
	sampleFileCount    = 16
	sampleEntryLimit   = 128
)

func compressionProfile(source string, level int) zstd.EncoderLevel {
	profile := zstd.EncoderLevelFromZstd(level)
	if profile != zstd.SpeedFastest {
		return profile
	}
	var visited, regular, small int
	var totalBytes, smallBytes int64
	err := filepath.WalkDir(source, func(_ string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		visited++
		if d.Type().IsRegular() {
			info, err := d.Info()
			if err != nil {
				return err
			}
			regular++
			totalBytes += info.Size()
			if info.Size() <= packReadAheadLimit {
				small++
				smallBytes += info.Size()
			}
		}
		if regular == sampleFileCount || visited == sampleEntryLimit {
			return fs.SkipAll
		}
		return nil
	})
	// Ошибки обхода обработает основной писатель. Выбор профиля не подменяет проверку файлов.
	if err == nil && regular == sampleFileCount && small*4 >= regular*3 && smallBytes >= totalBytes-smallBytes {
		return zstd.SpeedDefault
	}
	return profile
}
