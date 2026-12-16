//go:build darwin || linux

// Индекс групповых правок. Единственный проход каталога распределяет записи
// по выбранным поддеревьям, в том числе по неявным папкам без записи в ZIP.
package main

import (
	"fmt"
	"path"
	"strings"
)

// indexBatch исключает пересечения источников и назначений до запуска кодека.
// Корни добавляемых с диска деревьев дополнительно проверяет planBatch.
func indexBatch(p batchPlan) (map[string][]string, error) {
	reserved := make(map[string]bool)
	sources := make(map[string][]string)
	for _, e := range p.edits {
		names := []string{e.Name}
		if e.Op == "rename" || e.Op == "copy" {
			names = append(names, e.Target)
		}
		for _, n := range names {
			if !batchName(n) {
				return nil, fmt.Errorf("invalid archive path: %q", n)
			}
			if _, used := reserved[n]; used {
				return nil, fmt.Errorf("overlapping changes: %q", n)
			}
			reserved[n] = n != e.Name || e.Op == "file" || e.Op == "folder"
		}
		if e.Op == "rename" || e.Op == "delete" || e.Op == "copy" {
			sources[e.Name] = nil
		}
	}
	for n, destination := range reserved {
		for dir := path.Dir(n); dir != "."; dir = path.Dir(dir) {
			if _, used := reserved[dir]; used {
				return nil, fmt.Errorf("overlapping changes: %q", n)
			}
			if row, ok := p.expected[dir]; destination && ok && !row.Directory {
				return nil, fmt.Errorf("file blocks destination: %q", dir)
			}
		}
	}
	for n := range p.expected {
		for prefix := n; prefix != ""; {
			if destination, ok := reserved[prefix]; ok {
				if destination {
					return nil, fmt.Errorf("entry exists: %q", prefix)
				}
				if _, wanted := sources[prefix]; wanted {
					sources[prefix] = append(sources[prefix], n)
				}
				break
			}
			i := strings.LastIndexByte(prefix, '/')
			if i < 0 {
				break
			}
			prefix = prefix[:i]
		}
	}
	return sources, nil
}
