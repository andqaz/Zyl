// Публикация готового результата на Linux с атомарной проверкой свободного имени.
package publish

import "golang.org/x/sys/unix"

// Move переименовывает файл или каталог на целевом томе, сохраняя существующий результат другого процесса.
func Move(source, target string) error {
	return unix.Renameat2(unix.AT_FDCWD, source, unix.AT_FDCWD, target, unix.RENAME_NOREPLACE)
}
