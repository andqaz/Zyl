// Проверяет пути ссылок и восстанавливает их после записи данных. Имена жёстких ссылок относятся к корню TAR.
package tarstream

import (
	"archive/tar"
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

type archiveLink struct {
	name, target string
	hard         bool
}

func parseLink(name string, h *tar.Header) (archiveLink, error) {
	target := filepath.FromSlash(h.Linkname)
	check := target
	if h.Typeflag == tar.TypeSymlink {
		check = filepath.Join(filepath.Dir(name), target)
	}
	// Разрешаем начальные ../ у ссылок на соседние каталоги. После первого имени
	// такой компонент может иначе разрешиться при наличии цепочки символических ссылок.
	trimmed := h.Linkname
	for strings.HasPrefix(trimmed, "../") {
		trimmed = strings.TrimPrefix(trimmed, "../")
	}
	if target == "" || filepath.IsAbs(target) || filepath.VolumeName(target) != "" || !filepath.IsLocal(check) || strings.ContainsAny(h.Linkname, "\\:\x00") || strings.Contains("/"+trimmed+"/", "/../") {
		return archiveLink{}, fmt.Errorf("недопустимая ссылка TAR: %q", target)
	}
	return archiveLink{name, target, h.Typeflag == tar.TypeLink}, nil
}

func restoreLinks(root *os.Root, links []archiveLink) error {
	for _, l := range links {
		if !l.hard {
			continue
		}
		info, err := root.Lstat(l.target)
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() {
			return fmt.Errorf("цель жёсткой ссылки TAR должна быть файлом: %q", l.target)
		}
		if err = root.Link(l.target, l.name); err != nil {
			return err
		}
	}
	for _, l := range links {
		if l.hard {
			continue
		}
		// Если при быстрой распаковке публикуется единственная корневая папка,
		// относительная ссылка в соседнюю ветвь допустима только при её наличии.
		top, _, _ := strings.Cut(l.name, string(filepath.Separator))
		resolved := filepath.Join(filepath.Dir(l.name), l.target)
		targetTop, _, _ := strings.Cut(resolved, string(filepath.Separator))
		if top != targetTop && strings.HasPrefix(l.target, ".."+string(filepath.Separator)) {
			if resolved == "." {
				return fmt.Errorf("ссылка %q указывает на рабочий корень", l.name)
			}
			if _, err := root.Lstat(targetTop); err != nil {
				return err
			}
		}
		if err := root.Symlink(l.target, l.name); err != nil {
			return err
		}
	}
	return nil
}
