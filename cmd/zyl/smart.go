// Публикует распакованный каталог рядом с архивом, учитывая общую корневую папку и коллизии имён.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"zyl/internal/publish"
)

func publishSmart(stage, target string, useRoot bool) error {
	// Только один элемент на верхнем уровне может стать общей корневой папкой.
	entries, err := os.ReadDir(stage)
	if err != nil {
		return err
	}
	// Если у архива одна корневая папка, публикуем её саму, чтобы не получить двойную вложенность.
	source := stage
	if useRoot && len(entries) == 1 && entries[0].IsDir() {
		source = filepath.Join(stage, entries[0].Name())
		target = filepath.Join(filepath.Dir(target), entries[0].Name())
	}
	// Первое имя сохраняем, при конфликте используем числовой суффикс.
	for i := 1; ; i++ {
		// Переименование проверяет свободное имя атомарно, в том числе при одновременной распаковке двух архивов.
		dest := target
		if i > 1 {
			dest = fmt.Sprintf("%s (%d)", target, i)
		}
		err = publish.Move(source, dest)
		if err == nil {
			fmt.Fprintln(os.Stdout, "OUTPUT", dest)
			return nil
		}
		// Продолжаем только при занятом имени, прочие ошибки возвращаем вызывающему.
		if _, exists := os.Lstat(dest); exists != nil {
			return err
		}
	}
}
