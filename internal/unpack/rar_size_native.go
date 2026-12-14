//go:build zyl_rar

// Использует потоковый обход заголовков из сборки rardecode для Zyl.
package unpack

import (
	"errors"
	rar "github.com/nwaples/rardecode/v2"
)

func visitRAR(path string, visit func(*rar.FileHeader), options ...rar.Option) error {
	return rar.VisitHeaders(path, visit, options...)
}

const supportsCompactRAR = true

// OpenConversionRAR открывает архив для последовательного чтения. Компактный
// режим требует возможности восстановить историю до публикации текущей записи.
func OpenConversionRAR(path string, compact bool) (*rar.ReadCloser, error) {
	if compact {
		return rar.OpenReader(path, rar.BufferSize(128<<10), rar.CompactSolid())
	}
	return rar.OpenReader(path, rar.BufferSize(128<<10))
}

// NeedsFullHistory отличает длинную ссылку от ошибки ввода или CRC.
func NeedsFullHistory(err error) bool { return errors.Is(err, rar.ErrFullHistory) }
