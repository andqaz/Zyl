//go:build linux || darwin

// Связывает параметры нативного диалога с кодеками. Все промежуточные
// файлы принадлежат каталогу, который удаляет родитель desktop-job.
package main

import (
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"zyl/internal/publish"
	"zyl/internal/tarstream"
	"zyl/internal/volumes"
)

func desktopPackArgs(encrypted bool) []string {
	args := []string{"pack", "-progress", "-level", envDefault("ZYL_LEVEL", "5"), "-j", envDefault("ZYL_PACK_THREADS", "0")}
	for _, opt := range []string{"verify", "solid", "skip-empty-dirs"} {
		if opt == "verify" && encrypted {
			continue
		}
		if os.Getenv("ZYL_MAC_"+strings.ToUpper(strings.ReplaceAll(opt, "-", "_"))) == "1" {
			args = append(args, "-"+opt)
		}
	}
	return args
}

func publishDesktopArchive(candidate, dest string, stopped <-chan struct{}) error {
	size, err := strconv.ParseUint(envDefault("ZYL_MAC_VOLUME", "0"), 10, 42)
	if err != nil {
		return err
	}
	if size == 0 {
		return publish.Move(candidate, dest)
	}
	if ext := strings.ToLower(filepath.Ext(dest)); ext != ".zip" && ext != ".7z" {
		return fmt.Errorf("split output requires ZIP or 7z")
	}
	if _, err := os.Lstat(dest); err == nil {
		return &os.PathError{Op: "create", Path: dest, Err: os.ErrExist}
	} else if !errors.Is(err, os.ErrNotExist) {
		return err
	}
	return volumes.Create(candidate, dest, int64(size)<<20, func(w io.Writer) error {
		file, err := os.Open(candidate)
		if err != nil {
			return err
		}
		defer file.Close()
		buf := make([]byte, 512<<10)
		for {
			select {
			case <-stopped:
				return fmt.Errorf("cancelled")
			default:
			}
			n, e := file.Read(buf)
			if n > 0 {
				if _, err := w.Write(buf[:n]); err != nil {
					return err
				}
			}
			if e == io.EOF {
				return nil
			}
			if e != nil {
				return e
			}
		}
	})
}

// Для потокового ZIP не создаём распакованное дерево. При неподдерживаемом
// методе кодирования используем общий безопасный путь извлечения и упаковки.
func convertDesktopArchive(source, dest string) error {
	ext := strings.ToLower(filepath.Ext(dest))
	if ext != ".zip" && ext != ".7z" {
		return fmt.Errorf("unsupported conversion target")
	}
	level := envDefault("ZYL_LEVEL", "5")
	kind := tarstream.Detect(source)
	if ext == ".zip" && (kind == ".7z" || kind == ".rar" || tarstream.Format(kind) != "") {
		err := writeConversion(dest, func(out *os.File) error {
			n, err := strconv.Atoi(level)
			if err != nil {
				return err
			}
			return streamToZIP(out, sourceScan(source, kind, false, false), n, 0)
		})
		if !errors.Is(err, errRepackFallback) {
			return err
		}
	}
	root := filepath.Join(filepath.Dir(dest), "unpacked")
	if err := extractCommand([]string{"--", source, root}); err != nil {
		return err
	}
	return run([]string{"pack", "-progress", "-level", level, "-j", envDefault("ZYL_PACK_THREADS", "0"), "--", root, dest})
}

// Ограничиваем фактический поток независимо от заявленного размера в каталоге.
type nestedOutput struct {
	file      *os.File
	remaining int
}

// Write останавливает декодирование до записи данных сверх лимита просмотра.
func (out *nestedOutput) Write(data []byte) (int, error) {
	if len(data) > out.remaining {
		return 0, errors.New("nested archive exceeds 256 MiB")
	}
	n, err := out.file.Write(data)
	out.remaining -= n
	return n, err
}
