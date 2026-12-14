//go:build !windows

// На Unix используем перечисление каталога и метаданные стандартной библиотеки.
package sourcebytes

func scanDir(path string) (int64, []string, error) { return scanEntries(path) }
