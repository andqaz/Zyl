//go:build !windows

// Оптимизированное синхронное чтение использует Windows API.
// На остальных платформах prepare открывает файл стандартным путём.
package sourcebytes

// ReadTinyFile возвращает число прочитанных байтов и ошибку. При false
// вызывающий должен использовать обычное открытие файла, включая длинные пути.
func ReadTinyFile(string, []byte) (int, error, bool) { return 0, nil, false }
