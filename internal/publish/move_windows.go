// Публикация готового файла или каталога в Windows одним переименованием на целевом томе.
package publish

import "golang.org/x/sys/windows"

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
	return windows.MoveFileEx(a, b, 0)
}
