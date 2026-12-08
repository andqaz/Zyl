// Восстанавливает относительные ссылки Unix после обычных записей архива.
// Упорядочивание по глубине исключает создание дочерней записи через ранее
// восстановленную ссылку. Ссылки в системные каталоги здесь не поддерживаются.
package unpack

import (
	"fmt"
	"io"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"sort"
	"strings"
)

type archiveLink struct{ name, target string }

// ValidLinkTarget проверяет относительную цель ссылки с учётом расположения
// записи. Начальные «../» разрешены внутри дерева, включая ссылки npm .bin.
func ValidLinkTarget(name, target string) bool {
	if len(target) > 4096 || strings.ContainsAny(target, "\\:\x00") {
		return false
	}
	dir := path.Dir(name)
	for strings.HasPrefix(target, "../") {
		if dir == "." {
			return false
		}
		dir = path.Dir(dir)
		target = strings.TrimPrefix(target, "../")
	}
	return target != "." && fs.ValidPath(target)
}

func restoreLinks(root *os.Root, links []entry) error {
	sort.Slice(links, func(i, j int) bool { return strings.Count(links[i].name, "/") > strings.Count(links[j].name, "/") })
	var pending []archiveLink
	for _, e := range links {
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		const maxTarget = 4096
		if e.size == 0 || e.size > maxTarget {
			return fmt.Errorf("%s: invalid link length", name)
		}
		stream, err := e.open()
		if err != nil {
			return err
		}
		data, err := io.ReadAll(io.LimitReader(stream, maxTarget+1))
		closeErr := stream.Close()
		if err != nil {
			return err
		}
		if closeErr != nil {
			return closeErr
		}
		target := string(data)
		if uint64(len(data)) != e.size || !ValidLinkTarget(e.name, target) {
			return fmt.Errorf("%s: unsupported link target %q", name, target)
		}
		// ��� ���������� ������������ �������� ����� ����� ���� ����������
        // ��������. ������ � �������� ����� ������ ����� � ������ ������.
        if strings.HasPrefix(target, "../") {
            top, _, _ := strings.Cut(e.name, "/")
            destTop, _, _ := strings.Cut(path.Join(path.Dir(e.name), target), "/")
            if top != destTop {
                if _, err := root.Lstat(destTop); err != nil {
                    return fmt.Errorf("%s: link outside published tree: %w", name, err)
                }
            }
        }
        if err := root.MkdirAll(filepath.Dir(name), 0755); err != nil {
			return err
		}
		suffix := target
		for strings.HasPrefix(suffix, "../") {
			suffix = suffix[3:]
		}
		_, err = filepath.Localize(suffix)
		if err != nil {
			return err
		}
		pending = append(pending, archiveLink{name, filepath.FromSlash(target)})
	}
	return restorePlatformLinks(root, pending)
}
