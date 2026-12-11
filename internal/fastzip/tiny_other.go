//go:build !windows

// Оптимизированное синхронное чтение использует Windows API.
// На остальных платформах prepare открывает файл стандартным путём.
package fastzip

func readTinyFile(string, []byte) (int, error, bool) { return 0, nil, false }
