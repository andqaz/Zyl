//go:build linux || darwin

// Извлекает выбранные записи потоковых форматов в закрытый рабочий каталог
// интерфейса. Публикацией, конфликтами и отменой управляет desktop-job.
package main

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"zyl/internal/tarstream"
)

func selectStream(source, target, manifest string) error {
	data, err := os.ReadFile(manifest)
	if err != nil {
		return err
	}
	var edits []batchEdit
	if err := json.Unmarshal(data, &edits); err != nil {
		return err
	}
	wanted := make(map[string]bool)
	for _, edit := range edits {
		if !batchName(edit.Name) {
			return fmt.Errorf("invalid member %q", edit.Name)
		}
		wanted[edit.Name] = false
	}
	if len(wanted) == 0 {
		return fmt.Errorf("empty selection")
	}
	if err := os.Mkdir(target, 0700); err != nil {
		return err
	}
	format := tarstream.Detect(source)
	if tarstream.Format(format) != "" {
		input, err := os.Open(source)
		if err != nil {
			return err
		}
		defer input.Close()
		include := func(name string) bool {
			for p := name; p != "."; p = filepath.Dir(p) {
				if _, ok := wanted[p]; ok {
					wanted[p] = true
					return true
				}
				if !strings.Contains(p, "/") {
					break
				}
			}
			return false
		}
		if err := tarstream.ExtractSelected(input, target, format, 0, include); err != nil {
			return err
		}
	} else {
		name, err := tarstream.SingleName(source)
		if err != nil {
			return err
		}
		if _, ok := wanted[name]; ok {
			if err := decompressFile(source, filepath.Join(target, name), format, 0, nil); err != nil {
				return err
			}
			wanted[name] = true
		}
	}
	for name, found := range wanted {
		if !found {
			return fmt.Errorf("missing member %q", name)
		}
	}
	return nil
}
