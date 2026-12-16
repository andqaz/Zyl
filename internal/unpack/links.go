// Восстанавливает относительные ссылки Unix после обычных записей архива.
// Упорядочивание по глубине исключает создание дочерней записи через ранее
// восстановленную ссылку. Ссылки в системные каталоги здесь не поддерживаются.
package unpack

import (
	"fmt"
	"hash/crc32"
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

func restoreLinks(root *os.Root, links []entry, onSkipped func()) error {
	sort.Slice(links, func(i, j int) bool { return strings.Count(links[i].name, "/") > strings.Count(links[j].name, "/") })
	var pending []archiveLink
	for _, e := range links {
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		const maxTarget = 4096
		limit := maxTarget
		if e.reparse {
			limit = 16 << 10
		}
		if e.size == 0 || e.size > uint64(limit) {
			return fmt.Errorf("%s: invalid link length", name)
		}
		stream, err := e.open()
		if err != nil {
			return err
		}
		data, err := io.ReadAll(io.LimitReader(stream, int64(limit)+1))
		closeErr := stream.Close()
		if err != nil {
			return err
		}
		if closeErr != nil {
			return closeErr
		}
		target := string(data)
		if uint64(len(data)) != e.size || (e.checkCRC && crc32.ChecksumIEEE(data) != e.crc) {
			return fmt.Errorf("%s: invalid link data", name)
		}
		if e.reparse {
			target, err = reparseTarget(data)
			if err != nil {
				return fmt.Errorf("%s: %w", name, err)
			}
		}
		// Unix-приложения сохраняют служебные ссылки вида «адрес:PID».
		// Как и абсолютные пути, их нельзя восстанавливать автоматически.
		// Только интерактивный клиент может согласовать пропуск всей группы.
		if onSkipped != nil && !e.reparse && !strings.ContainsRune(target, 0) &&
			(path.IsAbs(target) || strings.ContainsRune(target, ':')) {
			onSkipped()
			continue
		}
		if !ValidLinkTarget(e.name, target) {
			return fmt.Errorf("%s: unsupported link target %q", name, target)
		}
		// При публикации единственная корневая папка может быть перенесена
		// отдельно. Ссылка в соседнюю ветвь должна вести в дерево архива.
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
