//go:build darwin || linux

// Подготавливает общее дерево выделенных источников для одного запуска упаковки.
// Жёсткие ссылки на обычные файлы позволяют не дублировать их на том же томе.
package main

import (
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"zyl/internal/tarstream"
)

func packSelection(manifest, candidate string) error {
	data, err := os.ReadFile(manifest)
	if err != nil {
		return err
	}
	var edits []batchEdit
	if err = json.Unmarshal(data, &edits); err != nil {
		return err
	}
	if len(edits) == 0 {
		return fmt.Errorf("empty selection")
	}
	root := filepath.Join(filepath.Dir(candidate), "files")
	if err = os.Mkdir(root, 0700); err != nil {
		return err
	}
	for _, e := range edits {
		if !batchName(e.Name) || filepath.Base(e.Name) != e.Name {
			return fmt.Errorf("invalid name: %s", e.Name)
		}
		source, err := filepath.Abs(e.Target)
		if err != nil {
			return err
		}
		if rel, _ := filepath.Rel(source, root); filepath.IsLocal(rel) {
			return fmt.Errorf("output inside source")
		}
		if err = filepath.WalkDir(source, func(file string, d fs.DirEntry, err error) error {
			if err != nil {
				return err
			}
			rel, err := filepath.Rel(source, file)
			if err != nil {
				return err
			}
			to := filepath.Join(root, e.Name, rel)
			if d.IsDir() {
				return os.Mkdir(to, 0755)
			}
			if d.Type()&fs.ModeSymlink != 0 {
				target, err := os.Readlink(file)
				if err != nil {
					return err
				}
				return os.Symlink(target, to)
			}
			if !d.Type().IsRegular() {
				return fmt.Errorf("unsupported file: %s", file)
			}
			if err = os.Link(file, to); err == nil {
				return nil
			}
			return copyBatchFile(file, to)
		}); err != nil {
			return err
		}
	}
	args := []string{"pack", "-progress", "-level", envDefault("ZYL_LEVEL", "5"), "-j", envDefault("ZYL_PACK_THREADS", "0")}
	if os.Getenv("ZYL_MULTI_ENCRYPT") == "1" {
		args = append(args, "-password")
	}
	return run(append(args, "--", root, candidate))
}

func envDefault(key, fallback string) string {
	if value := os.Getenv(key); value != "" {
		return value
	}
	return fallback
}

func outputSuffix(name string) string {
	if suffix := tarstream.Format(name); suffix != "" {
		return suffix
	}
	return filepath.Ext(name)
}
