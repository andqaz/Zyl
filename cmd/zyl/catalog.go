// Машиночитаемый каталог ZIP и 7z для WinUI. Пароль заголовка передаётся через стандартный ввод.
package main

import (
	"archive/tar"
	"archive/zip"
	"encoding/json"
	"errors"
	"fmt"
	sz "github.com/bodgit/sevenzip"
	rar "github.com/nwaples/rardecode/v2"
	"io"
	"os"
	"path/filepath"
	"strings"
	"zyl/internal/cab"
	"zyl/internal/tarstream"
	"zyl/internal/zipname"
)

type memberInfo struct {
	// Полное имя, по которому просмотрщик затем запрашивает запись.
	Name string
	// Распакованный размер в байтах.
	Size uint64
	// Даёт интерфейсу отличить папку от пустого файла.
	Directory bool
	// Определяет необходимость запроса пароля при чтении.
	Encrypted    bool
	CodePage     uint   `json:",omitempty"`
	AutoEncoding string `json:",omitempty"`
}

func writeCatalog(path string, cp uint) error {
	return encodeCatalog(path, cp, os.Stdin, os.Stdout)
}

func encodeCatalog(path string, cp uint, input io.Reader, output io.Writer) error {
	// Пустой каталог сериализуется как массив, который ожидает просмотрщик.
	entries := []memberInfo{}
	format := tarstream.Format(path)
	if format == "" {
		format = strings.ToLower(filepath.Ext(path))
	}
	switch format {
	case ".gz", ".xz", ".bz2", ".zst", ".lz4":
		entry, err := singleMember(path)
		if err != nil {
			return err
		}
		entries = append(entries, entry)
	case ".tar", ".tar.zst", ".tar.gz", ".tar.xz", ".tar.lz4", ".tar.bz2":
		err := tarstream.Visit(path, func(h *tar.Header, _ io.Reader) error {
			entries = append(entries, memberInfo{Name: h.Name, Size: uint64(h.Size), Directory: h.Typeflag == tar.TypeDir})
			return nil
		})
		if err != nil {
			return err
		}
	case ".zip":
		// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
		z, err := zip.OpenReader(path)
		if err != nil {
			return err
		}
		defer z.Close()
		detected := zipname.Detect(z.File)
		if cp == 0 {
			cp = detected
		}
		for _, f := range z.File {
			name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
			if err != nil {
				return err
			}
			entries = append(entries, memberInfo{name, f.UncompressedSize64, f.Mode().IsDir(), f.Flags&1 != 0, cp, ""})
		}
		if len(entries) > 0 {
			entries[0].AutoEncoding = zipname.DetectionLabel(z.File, detected)
		}
	case ".iso", ".dmg":
		var err error
		entries, err = engineCatalog(path)
		if err != nil {
			return err
		}
	case ".cab":
		a, err := cab.Open(path)
		if errors.Is(err, cab.ErrUnsupported) {
			entries, err = engineCatalog(path)
			if err != nil {
				return err
			}
			break
		}
		if err != nil {
			return err
		}
		defer a.Close()
		for _, f := range a.Files {
			entries = append(entries, memberInfo{Name: f.Name, Size: uint64(f.Size)})
		}
	case ".rar":
		files, err := rar.List(path)
		if errors.Is(err, rar.ErrArchiveEncrypted) {
			pass, readErr := io.ReadAll(io.LimitReader(input, 65536))
			if readErr != nil {
				return readErr
			}
			files, err = rar.List(path, rar.Password(strings.TrimRight(string(pass), "\r\n")))
		}
		if err != nil {
			return err
		}
		for _, f := range files {
			entries = append(entries, memberInfo{Name: f.Name, Size: uint64(max(f.UnPackedSize, 0)), Directory: f.IsDir, Encrypted: f.Encrypted || f.HeaderEncrypted})
		}
	case ".7z":
		// Ввод пароля ограничен по длине и остаётся вне командной строки.
		pass, err := io.ReadAll(io.LimitReader(input, 65536))
		if err != nil {
			return err
		}
		// Пароль может понадобиться ещё до получения имён записей 7z.
		z, err := sz.OpenReaderWithPassword(path, strings.TrimRight(string(pass), "\r\n"))
		if err != nil {
			var readErr *sz.ReadError
			if errors.As(err, &readErr) && readErr.Encrypted {
				return fmt.Errorf("encrypted 7z header: %w", err)
			}
			return err
		}
		defer z.Close()
		for _, f := range z.File {
			entries = append(entries, memberInfo{f.Name, f.UncompressedSize, f.Mode().IsDir(), false, 0, ""})
		}
	default:
		return fmt.Errorf("ZIP / 7z")
	}
	return json.NewEncoder(output).Encode(entries)
}
