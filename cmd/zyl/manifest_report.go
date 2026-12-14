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
	skip := ""
	base, err := filepath.Abs(dir)
	if err != nil {
		return err
	}
	list, err := filepath.Abs(path)
	if err != nil {
		return err
	}
	if rel, err := filepath.Rel(base, list); err == nil && filepath.IsLocal(rel) {
		skip = filepath.ToSlash(rel)
	}
	r := hashReport{Changed: []string{}, Missing: []string{}, Extra: []string{}}
	err = scanHashes(dir, len(expected), skip, func(name string) (hashResult, error) {
		want, ok := expected[name]
		if !ok {
			r.Extra = append(r.Extra, name)
			return nil, nil
		}
		delete(expected, name)
		return func(got [sha256.Size]byte) error {
			mu.Lock()
			defer mu.Unlock()
			if want == got {
				r.Matched++
			} else {
				r.Changed = append(r.Changed, name)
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
	return encoder.Encode(r)
}
