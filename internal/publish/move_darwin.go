// Публикация готового результата на macOS с эксклюзивным переименованием.
package publish

import "golang.org/x/sys/unix"

// Move переименовывает файл или каталог на целевом томе, сохраняя существующий результат другого процесса.
func Move(source, target string) error {
	return unix.RenameatxNp(unix.AT_FDCWD, source, unix.AT_FDCWD, target, unix.RENAME_EXCL)
}
