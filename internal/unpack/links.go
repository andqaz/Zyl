// Восстанавливает относительные ссылки Unix после обычных записей архива.
// Упорядочивание по глубине исключает создание дочерней записи через ранее
// восстановленную ссылку. Ссылки в системные каталоги здесь не поддерживаются.
package unpack

import (
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

type archiveLink struct{ name, target string }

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
		if uint64(len(data)) != e.size || !fs.ValidPath(target) || target == "." || strings.ContainsAny(target, "\\:\x00") {
			return fmt.Errorf("%s: unsupported link target %q", name, target)
		}
		if err := root.MkdirAll(filepath.Dir(name), 0755); err != nil {
			return err
		}
		target, err = filepath.Localize(target)
		if err != nil {
			return err
		}
		pending = append(pending, archiveLink{name, target})
	}
	return restorePlatformLinks(root, pending)
}
