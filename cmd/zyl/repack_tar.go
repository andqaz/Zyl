// Индексирует обычный TAR для прямой конвертации в 7z.
// Кодировщик получает байты по смещению из открытого исходника.
// Ссылки и разреженные записи требуют штатного обработчика распаковки.
package main

import (
	"archive/tar"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"zyl/internal/tarstream"
)

func repackTAR(args []string) error {
	if (len(args) != 3 && len(args) != 4) || runtime.GOOS != "windows" {
		return fmt.Errorf("ZYL_REPACK_FALLBACK")
	}
	format := tarstream.Detect(args[0])
	if format != ".tar" || filepath.Ext(args[1]) == ".zip" {
		return repackStream(args)
	}
	if args[2] != "1" || filepath.Ext(args[1]) != ".7z" {
		return errRepackFallback
	}
	source, err := os.Open(args[0])
	if err != nil {
		return err
	}
	defer source.Close()
	plan, err := tarPlan(source)
	if err != nil {
		return err
	}
	return writeConversion(args[1], func(out *os.File) error { return feedSeven(out, plan) })
}

var errRepackFallback = fmt.Errorf("ZYL_REPACK_FALLBACK")

// tarMember отбрасывает ссылки и разреженные записи до чтения содержимого.
func tarMember(h *tar.Header, r io.Reader, visit func(sevenMember) error) error {
	if h.Size < 0 {
		return errRepackFallback
	}
	for key := range h.PAXRecords {
		if strings.HasPrefix(key, "GNU.sparse.") {
			return errRepackFallback
		}
	}
	name := strings.TrimPrefix(h.Name, "./")
	switch h.Typeflag {
	case tar.TypeDir:
		if h.Size != 0 {
			return errRepackFallback
		}
		if h.Name == "./" || h.Name == "." {
			return nil
		}
		name = strings.TrimSuffix(name, "/") + "/"
	case tar.TypeReg:
		if strings.HasSuffix(name, "/") {
			return errRepackFallback
		}
	default:
		return errRepackFallback
	}
	return visit(sevenMember{Name: name, UncompressedSize64: uint64(h.Size), Modified: h.ModTime, mode: h.FileInfo().Mode(), open: func() (io.ReadCloser, error) { return io.NopCloser(r), nil }})
}

// В обычном TAR заголовок сразу даёт смещение данных для произвольного чтения.
func tarPlan(source *os.File) ([]sevenMember, error) {
	reader := tar.NewReader(source)
	return collectPlan(func(add func(sevenMember) error) error {
		for {
			h, err := reader.Next()
			if err == io.EOF {
				return nil
			}
			if err == tar.ErrHeader {
				return errRepackFallback
			}
			if err != nil {
				return err
			}
			err = tarMember(h, reader, func(item sevenMember) error {
				offset, err := source.Seek(0, io.SeekCurrent)
				if err != nil {
					return err
				}
				size := int64(item.UncompressedSize64)
				item.open = func() (io.ReadCloser, error) { return io.NopCloser(io.NewSectionReader(source, offset, size)), nil }
				return add(item)
			})
			if err != nil {
				return err
			}
		}
	})
}
