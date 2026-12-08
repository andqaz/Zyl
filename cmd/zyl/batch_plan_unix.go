//go:build darwin || linux

// Планирует транзакцию по каталогу архива. Пересечения запрещены до вызова
// кодека, поэтому порядок команд внутри одной группы не меняет их смысл.
package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"strconv"
	"strings"
)

type batchEdit struct{ Op, Name, Target string }
type batchPlan struct {
	edits     []batchEdit
	expected  map[string]memberInfo
	encrypted bool
}

func batchCatalog(archive, password string) (map[string]memberInfo, error) {
	var out bytes.Buffer
	cp, _ := strconv.ParseUint(os.Getenv("ZYL_ENCODING"), 10, 32)
	if err := encodeCatalog(archive, uint(cp), strings.NewReader(password), &out); err != nil {
		return nil, err
	}
	var rows []memberInfo
	if err := json.Unmarshal(out.Bytes(), &rows); err != nil {
		return nil, err
	}
	entries := make(map[string]memberInfo, len(rows))
	for _, row := range rows {
		name := strings.TrimSuffix(row.Name, "/")
		if _, exists := entries[name]; exists {
			return nil, fmt.Errorf("duplicate entry: %q", name)
		}
		entries[name] = row
	}
	return entries, nil
}

func batchName(s string) bool {
	return s != "." && fs.ValidPath(s) && !strings.ContainsAny(s, "\\\r\n\x00")
}
func within(name, root string) bool { return name == root || strings.HasPrefix(name, root+"/") }

func planBatch(archive, manifest, password string) (batchPlan, error) {
	var p batchPlan
	data, err := os.ReadFile(manifest)
	if err != nil {
		return p, err
	}
	if err = json.Unmarshal(data, &p.edits); err != nil {
		return p, err
	}
	if len(p.edits) == 0 {
		return p, fmt.Errorf("empty batch")
	}
	p.expected, err = batchCatalog(archive, password)
	if err != nil {
		return p, err
	}
	for _, row := range p.expected {
		p.encrypted = p.encrypted || row.Encrypted
	}
	var reserved []string
	for _, e := range p.edits {
		names := []string{e.Name}
		if e.Op == "rename" {
			names = append(names, e.Target)
		}
		for _, n := range names {
			if !batchName(n) {
				return p, fmt.Errorf("invalid archive path: %q", n)
			}
			for _, prior := range reserved {
				if within(n, prior) || within(prior, n) {
					return p, fmt.Errorf("overlapping changes: %q", n)
				}
			}
			reserved = append(reserved, n)
		}
		original, exists := p.expected[e.Name]
		switch e.Op {
		case "delete", "rename":
			if e.Op == "rename" && path.Dir(e.Name) != path.Dir(e.Target) {
				return p, fmt.Errorf("rename must keep parent folder")
			}
			moved := map[string]memberInfo{}
			for n, row := range p.expected {
				if e.Op == "rename" && within(n, e.Target) {
					return p, fmt.Errorf("entry exists: %q", e.Target)
				}
				if within(n, e.Name) {
					exists = true
					delete(p.expected, n)
					if e.Op == "rename" {
						moved[e.Target+n[len(e.Name):]] = row
					}
				}
			}
			if !exists {
				return p, fmt.Errorf("entry missing: %q", e.Name)
			}
			for n, row := range moved {
				p.expected[n] = row
			}
		case "add", "replace", "merge":
			if e.Op != "merge" && ((e.Op == "replace") != exists || original.Directory) || e.Op == "merge" && exists && !original.Directory {
				return p, fmt.Errorf("entry conflict: %q", e.Name)
			}
			for n, row := range p.expected {
				if (e.Op != "merge" && n != e.Name && within(n, e.Name)) || (n != e.Name && within(e.Name, n) && !row.Directory) {
					return p, fmt.Errorf("entry conflict: %q", n)
				}
			}
			info, err := os.Stat(e.Target)
			if err != nil {
				return p, err
			}
			if e.Op == "merge" && !info.IsDir() {
				return p, fmt.Errorf("directory expected: %s", e.Target)
			}
			if info.IsDir() && e.Op != "replace" {
				real, err := filepath.EvalSymlinks(e.Target)
				if err != nil {
					return p, err
				}
				original, err := filepath.EvalSymlinks(archive)
				if err != nil {
					return p, err
				}
				if rel, _ := filepath.Rel(real, original); filepath.IsLocal(rel) {
					return p, fmt.Errorf("input includes archive: %s", e.Target)
				}
				err = filepath.WalkDir(real, func(file string, d fs.DirEntry, err error) error {
					if err != nil {
						return err
					}
					rel, err := filepath.Rel(real, file)
					if err != nil {
						return err
					}
					name := path.Join(e.Name, filepath.ToSlash(rel))
					if !batchName(name) {
						return fmt.Errorf("invalid entry: %s", name)
					}
					if old, ok := p.expected[name]; ok && (e.Op != "merge" || old.Directory != d.IsDir()) {
						return fmt.Errorf("entry conflict: %q", name)
					}
					row := memberInfo{Name: name, Directory: d.IsDir()}
					if !d.IsDir() {
						if !d.Type().IsRegular() {
							return fmt.Errorf("unsupported entry: %s", file)
						}
						info, err := d.Info()
						if err != nil {
							return err
						}
						row.Size = uint64(info.Size())
						row.Encrypted = password != ""
					}
					p.expected[name] = row
					return nil
				})
				if err != nil {
					return p, err
				}
				continue
			}
			if !info.Mode().IsRegular() {
				return p, fmt.Errorf("not a regular file: %q", e.Target)
			}
			p.expected[e.Name] = memberInfo{Name: e.Name, Size: uint64(info.Size()), Encrypted: password != ""}
		default:
			return p, fmt.Errorf("unknown operation %q", e.Op)
		}
	}
	return p, nil
}
