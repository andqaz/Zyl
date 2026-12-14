//go:build !zyl_rar

// В обычной сборке Go перечисляет заголовки через стандартный каталог RAR.
package unpack

import rar "github.com/nwaples/rardecode/v2"

func visitRAR(path string, visit func(*rar.FileHeader), options ...rar.Option) error {
	files, err := rar.List(path, options...)
	if err != nil {
		return err
	}
	for _, f := range files {
		visit(&f.FileHeader)
	}
	return nil
}

const supportsCompactRAR = false

// OpenConversionRAR открывает архив для последовательного чтения. Компактный
// режим требует возможности восстановить историю до публикации текущей записи.
func OpenConversionRAR(path string, compact bool) (*rar.ReadCloser, error) {
	return rar.OpenReader(path, rar.BufferSize(128<<10))
}

// NeedsFullHistory отличает длинную ссылку от ошибки ввода или CRC.
func NeedsFullHistory(err error) bool { return false }
