// На Windows тип ссылки зависит от назначения. Сначала разрешаем зависимости,
// затем создаём ссылки либо материализуем их содержимое без прав администратора.
package unpack

import (
	"errors"
	"fmt"
	"golang.org/x/sys/windows"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
)

func restorePlatformLinks(root *os.Root, links []archiveLink) error {
	budget := 100000
	for len(links) > 0 {
		pending := links[:0]
		for _, link := range links {
			source := filepath.Join(filepath.Dir(link.name), link.target)
			_, err := root.Stat(source)
			if errors.Is(err, fs.ErrNotExist) {
				pending = append(pending, link)
				continue
			}
			if err != nil {
				return err
			}
			err = root.Symlink(link.target, link.name)
			if errors.Is(err, windows.ERROR_PRIVILEGE_NOT_HELD) || errors.Is(err, windows.ERROR_NOT_SUPPORTED) || errors.Is(err, windows.ERROR_INVALID_FUNCTION) {
				err = materializeLink(root, source, link.name, &budget)
			}
			if err != nil {
				return fmt.Errorf("%s: %w", link.name, err)
			}
		}
		if len(pending) == len(links) {
			return fmt.Errorf("unresolved link: %s", pending[0].name)
		}
		links = pending
	}
	return nil
}

func materializeLink(root *os.Root, source, target string, budget *int) error {
	if strings.HasPrefix(strings.ToLower(target)+string(filepath.Separator), strings.ToLower(source)+string(filepath.Separator)) {
		return fmt.Errorf("recursive link %s", target)
	}
	return fs.WalkDir(root.FS(), filepath.ToSlash(source), func(path string, e fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		*budget--
		if *budget < 0 {
			return fmt.Errorf("too many materialized link entries")
		}
		rel, err := filepath.Rel(source, filepath.FromSlash(path))
		if err != nil {
			return err
		}
		dest := filepath.Join(target, rel)
		if e.IsDir() {
			return root.Mkdir(dest, 0755)
		}
		if !e.Type().IsRegular() {
			return fmt.Errorf("unsupported nested link %s", path)
		}
		if err := root.Link(filepath.FromSlash(path), dest); err == nil {
			return nil
		}
		in, err := root.Open(filepath.FromSlash(path))
		if err != nil {
			return err
		}
		defer in.Close()
		out, err := root.OpenFile(dest, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0644)
		if err != nil {
			return err
		}
		_, err = io.Copy(out, in)
		return errors.Join(err, out.Close())
	})
}
