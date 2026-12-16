//go:build darwin || linux

// Переносит извлечённое выделение в рабочую папку кодека.
// Входные пути проверены планировщиком. Ссылки и специальные файлы
// нельзя передавать упаковщику как обычные файлы компьютера.
package main

import (
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
)

func stageCopies(plan batchPlan, stage, root string) error {
	if err := filepath.WalkDir(stage, func(name string, entry fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if !entry.IsDir() && !entry.Type().IsRegular() {
			return fmt.Errorf("unsupported entry: %s", name)
		}
		return nil
	}); err != nil {
		return err
	}
	for _, edit := range plan.edits {
		if edit.Op != "copy" {
			continue
		}
		dst := filepath.Join(root, filepath.FromSlash(edit.Target))
		if err := os.MkdirAll(filepath.Dir(dst), 0700); err != nil {
			return err
		}
		if _, err := os.Lstat(dst); !os.IsNotExist(err) {
			if err != nil {
				return err
			}
			return fmt.Errorf("entry exists: %q", edit.Target)
		}
		if err := os.Rename(filepath.Join(stage, filepath.FromSlash(edit.Name)), dst); err != nil {
			return err
		}
	}
	return nil
}
