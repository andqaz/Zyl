// Закрепляет результат сравнения ZIP до выбора действий в WinUI или CLI.
// Публичный отчёт сохраняет прежний формат. В отдельный план попадают
// отпечаток архива и SHA-256 новых и изменённых файлов без паролей.
package main

import (
	"archive/zip"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"

	"zyl/internal/zipname"
)

type zipUpdatePlan struct {
	Archive string
	Page    uint
	Files   map[string][sha256.Size]byte
	path    string
}

func archiveDigest(path string) (string, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err = io.Copy(h, f); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// Сравнение остаётся доступным, даже если безопасная перезапись невозможна.
func beginZIPPlan(src, path string, cp uint) (*zipUpdatePlan, error) {
	z, err := zip.OpenReader(src)
	if err != nil {
		return nil, err
	}
	defer z.Close()
	if cp == 0 {
		cp = zipname.Detect(z.File)
	}
	for _, f := range z.File {
		if f.Flags&1 != 0 || (f.Method != zip.Store && f.Method != zip.Deflate) {
			return nil, nil
		}
	}
	digest, err := archiveDigest(src)
	if err != nil {
		return nil, err
	}
	return &zipUpdatePlan{Archive: digest, Page: cp, path: path}, nil
}

// Наличие отдельного массива Delete обязательно для любых удалений.
// Записи каталогов не означают автоматического выбора их содержимого.
type zipSelection struct{ Add, Replace, Delete []string }

type zipAction uint8

const (
	addZIP zipAction = iota + 1
	replaceZIP
	deleteZIP
)

func (s zipSelection) actions() (map[string]zipAction, error) {
	selected := make(map[string]zipAction)
	for _, group := range []struct {
		action zipAction
		names  []string
	}{
		{addZIP, s.Add}, {replaceZIP, s.Replace}, {deleteZIP, s.Delete},
	} {
		for _, name := range group.names {
			path := strings.TrimSuffix(name, "/")
			if selected[name] != 0 || !fs.ValidPath(path) || path == "." || !filepath.IsLocal(path) || strings.ContainsAny(path, "\\:\x00") {
				return nil, fmt.Errorf("недопустимый выбор %q", name)
			}
			selected[name] = group.action
		}
	}
	if len(selected) == 0 {
		return nil, fmt.Errorf("не выбраны изменения")
	}
	return selected, nil
}
