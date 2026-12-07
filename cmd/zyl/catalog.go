// Машиночитаемый каталог ZIP и 7z для WinUI. Пароль заголовка передаётся через стандартный ввод.
package main

import (
	"archive/zip"
	"encoding/json"
	"fmt"
	sz "github.com/bodgit/sevenzip"
	"io"
	"os"
	"path/filepath"
	"strings"
)

type memberInfo struct {
	Name      string
	Size      uint64
	Directory bool
	Encrypted bool
}

func writeCatalog(path string) error {
	entries := []memberInfo{}
	switch strings.ToLower(filepath.Ext(path)) {
	case ".zip":
		z, err := zip.OpenReader(path)
		if err != nil {
			return err
		}
		defer z.Close()
		for _, f := range z.File {
			entries = append(entries, memberInfo{f.Name, f.UncompressedSize64, f.Mode().IsDir(), f.Flags&1 != 0})
		}
	case ".7z":
		pass, err := io.ReadAll(io.LimitReader(os.Stdin, 65536))
		if err != nil {
			return err
		}
		z, err := sz.OpenReaderWithPassword(path, strings.TrimRight(string(pass), "\r\n"))
		if err != nil {
			return err
		}
		defer z.Close()
		for _, f := range z.File {
			entries = append(entries, memberInfo{f.Name, f.UncompressedSize, f.Mode().IsDir(), false})
		}
	default:
		return fmt.Errorf("ZIP / 7z")
	}
	return json.NewEncoder(os.Stdout).Encode(entries)
}
