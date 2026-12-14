// Публикация готового файла или каталога в Windows одним переименованием на целевом томе.
package publish

import (
	"time"

	"golang.org/x/sys/windows"
)

// Move переносит подготовленный объект без копирования и без замены существующего имени.
func Move(source, target string) error {
	// Win32 ожидает нуль-терминированное имя. Встроенный нулевой символ возвращается как ошибка преобразования.
	a, err := windows.UTF16PtrFromString(source)
	if err != nil {
		return err
	}
	// Win32 ожидает нуль-терминированное имя. Встроенный нулевой символ возвращается как ошибка преобразования.
	b, err := windows.UTF16PtrFromString(target)
	if err != nil {
		return err
	}
	err = windows.MoveFileEx(a, b, 0)
	// После записи дочерних файлов Windows может кратковременно блокировать
	// перенос каталога. Каждая попытка сохраняет запрет замены назначения.
	for _, delay := range [...]time.Duration{5, 15, 40, 80} {
		if err != windows.ERROR_ACCESS_DENIED && err != windows.ERROR_SHARING_VIOLATION {
			break
		}
		time.Sleep(delay * time.Millisecond)
		err = windows.MoveFileEx(a, b, 0)
	}
	return err
}
