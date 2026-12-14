// Публикация готового результата на Linux с атомарной проверкой свободного имени.
package publish

import "golang.org/x/sys/unix"

// Move переименовывает файл или каталог на целевом томе, сохраняя существующий результат другого процесса.
func Move(source, target string) error {
	return MoveAt(source, unix.AT_FDCWD, target)
}

// MoveAt публикует запись относительно открытого каталога, сохраняя занятое имя.
func MoveAt(source string, parent int, target string) error {
	return unix.Renameat2(unix.AT_FDCWD, source, parent, target, unix.RENAME_NOREPLACE)
}
