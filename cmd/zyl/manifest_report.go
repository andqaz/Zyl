// Формирует совместимый с hash -manifest JSON и полный отчёт о различиях.
// Внешние имена служат ключами сравнения и никогда не открываются как пути.
package main

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
)

type hashReport struct {
	Matched                 int
	Changed, Missing, Extra []string
}

// Список внутри проверяемого дерева исключаем только по его собственному имени.
// Остальные файлы, в том числе другие списки, остаются частью проверки.
func manifestReport(out io.Writer, dir, path string) error {
	encoder := json.NewEncoder(out)
	var mu sync.Mutex
	if path == "" {
		sums := make(map[string]string)
		err := scanHashes(dir, 0, "", func(name string) (hashResult, error) {
			return func(sum [sha256.Size]byte) error {
				value := hex.EncodeToString(sum[:])
				mu.Lock()
				sums[name] = value
				mu.Unlock()
				return nil
			}, nil
		})
		if err != nil {
			return err
		}
		return encoder.Encode(sums)
	}
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	expected, err := readManifest(f)
	if err != nil {
		return err
	}
	return compareTree(out, dir, path, expected, nil)
}

// Сопоставляет дерево с эталоном, удаляя из карты найденные пути.
// Выводит JSON только после успешного чтения всех файлов.
func compareTree(out io.Writer, dir, path string, expected map[string][sha256.Size]byte, archive map[string]os.FileInfo) error {
	return compareWithPlan(out, dir, path, expected, archive, nil)
}

func compareWithPlan(out io.Writer, dir, path string, expected map[string][sha256.Size]byte, archive map[string]os.FileInfo, plan *zipUpdatePlan) error {
	var mu sync.Mutex
	skip := make(map[string]bool)
	base, err := filepath.Abs(dir)
	if err != nil {
		return err
	}
	exclude := func(name string) error {
		list, err := filepath.Abs(name)
		if err != nil {
			return err
		}
		if rel, err := filepath.Rel(base, list); err == nil && filepath.IsLocal(rel) {
			skip[filepath.ToSlash(rel)] = true
		}
		return nil
	}
	if err := exclude(path); err != nil {
		return err
	}
	for part := range archive {
		if err := exclude(part); err != nil {
			return err
		}
	}
	var stream *zipPlanStream
	if plan != nil {
		if err := exclude(plan.path); err != nil {
			return err
		}
		stream, err = plan.createStream()
		if err != nil {
			return err
		}
		defer stream.discard()
	}
	r := hashReport{Changed: []string{}, Missing: []string{}, Extra: []string{}}
	err = scanTree(dir, len(expected), skip, archive != nil, func(name string) (hashResult, error) {
		want, ok := expected[name]
		if !ok {
			r.Extra = append(r.Extra, name)
			if stream != nil {
				if strings.HasSuffix(name, "/") {
					mu.Lock()
					defer mu.Unlock()
					return nil, stream.record(addZIP, name, [sha256.Size]byte{})
				}
				return func(got [sha256.Size]byte) error {
					mu.Lock()
					defer mu.Unlock()
					return stream.record(addZIP, name, got)
				}, nil
			}
			return nil, nil
		}
		delete(expected, name)
		if strings.HasSuffix(name, "/") {
			mu.Lock()
			r.Matched++
			mu.Unlock()
			return nil, nil
		}
		return func(got [sha256.Size]byte) error {
			mu.Lock()
			defer mu.Unlock()
			if want == got {
				r.Matched++
			} else {
				r.Changed = append(r.Changed, name)
				if stream != nil {
					return stream.record(replaceZIP, name, got)
				}
			}
			return nil
		}, nil
	})
	if err != nil {
		return err
	}
	for name := range expected {
		r.Missing = append(r.Missing, name)
	}
	sort.Strings(r.Changed)
	sort.Strings(r.Missing)
	sort.Strings(r.Extra)
	for list, original := range archive {
		current, err := archiveIdentity(list)
		if err != nil {
			return err
		}
		if !os.SameFile(original, current) || !sameMetadata(original, current) {
			return changedDuringScan(list)
		}
	}
	if stream != nil {
		for _, name := range r.Missing {
			if err := stream.record(deleteZIP, name, [sha256.Size]byte{}); err != nil {
				return err
			}
		}
		if err := stream.finish(); err != nil {
			return err
		}
	}
	return json.NewEncoder(out).Encode(r)
}
