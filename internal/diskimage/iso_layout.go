// Планирует размещение ISO 9660 и Joliet. Два каталога ссылаются на одни
// и те же экстенты файлов; все адреса известны до начала записи образа.
package diskimage

import (
	"bytes"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"unicode/utf16"
)

const sector = 2048
const maxExtent = 0xfffff800

type imageEntry struct {
	source   string
	info     os.FileInfo
	names    [2][]byte
	parent   *imageEntry
	children []*imageEntry
	index    [2]uint16
	sorted   [2][]*imageEntry
	data     uint32
	dirs     [2]uint32
	sizes    [2]uint32
}

type isoPlan struct {
	dirs, files []*imageEntry
	ordered     [2][]*imageEntry
	tableSize   [2]uint32
	table       [2][2]uint32
	sectors     uint32
}

func blocks(size int64) int64 { return (size + sector - 1) / sector }

func identifiers(name string, dir bool, used map[string]int) ([2][]byte, error) {
	var ids [2][]byte
	// Joliet использует UCS-2. Имена, которые нельзя представить точно, требуют
	// другой файловой системы; молчаливое усечение разрушило бы соответствие путей.
	units := utf16.Encode([]rune(name))
	if len(units) > 103 || strings.ContainsAny(name, "/\\:*?\"<>|") {
		return ids, fmt.Errorf("имя не представимо в Joliet: %q", name)
	}
	for _, u := range units {
		if u >= 0xd800 && u <= 0xdfff {
			return ids, fmt.Errorf("имя вне UCS-2: %q", name)
		}
		ids[1] = append(ids[1], byte(u>>8), byte(u))
	}
	// Читатели ISO снимают одну конечную версию ";1". Сохраняем такой
	// буквальный суффикс исходного имени перед номером версии записи.
	if strings.HasSuffix(name, ";1") {
		ids[1] = append(ids[1], 0, ';', 0, '1')
	}
	ascii := strings.Map(func(c rune) rune {
		if c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '_' || c == '.' {
			return c
		}
		return '_'
	}, strings.ToUpper(name))
	if len(ascii) > 28 {
		ascii = ascii[:28]
	}
	base := ascii
	// У одинаковых усечённых имён все ранее проверенные суффиксы уже заняты.
	// Другие основы тоже могут породить такой псевдоним, поэтому проверяем
	// каждое новое имя по общему для каталога набору.
	n := used[base]
	for used[ascii] != 0 {
		suffix := "_" + strconv.Itoa(n)
		ascii = base[:min(len(base), 28-len(suffix))] + suffix
		n++
	}
	used[base] = max(1, n)
	used[ascii] = 1
	if !dir {
		ascii += ";1"
	}
	ids[0] = []byte(ascii)
	return ids, nil
}

func planISO(source string) (*isoPlan, error) {
	info, err := os.Stat(source)
	if err != nil {
		return nil, err
	}
	root := &imageEntry{source: source, info: info, index: [2]uint16{1, 1}}
	root.parent = root
	plan := &isoPlan{dirs: []*imageEntry{root}}
	for i := 0; i < len(plan.dirs); i++ {
		dir := plan.dirs[i]
		var entries []os.DirEntry
		if dir == root && !info.IsDir() {
			entries = []os.DirEntry{fs.FileInfoToDirEntry(info)}
		} else {
			entries, err = os.ReadDir(dir.source)
			if err != nil {
				return nil, err
			}
		}
		used := make(map[string]int, len(entries))
		for _, e := range entries {
			meta, err := e.Info()
			if err != nil {
				return nil, err
			}
			if !meta.IsDir() && !meta.Mode().IsRegular() {
				return nil, fmt.Errorf("тип не поддерживается в ISO: %s", e.Name())
			}
			names, err := identifiers(e.Name(), meta.IsDir(), used)
			if err != nil {
				return nil, err
			}
			path := filepath.Join(dir.source, e.Name())
			if dir == root && !info.IsDir() {
				path = source
			}
			child := &imageEntry{source: path, info: meta, names: names, parent: dir}
			dir.children = append(dir.children, child)
			if meta.IsDir() {
				if len(plan.dirs) == 65535 {
					return nil, fmt.Errorf("слишком много каталогов ISO")
				}

				plan.dirs = append(plan.dirs, child)
			} else {
				plan.files = append(plan.files, child)
			}
		}
	}
	next := int64(19)
	for tree := 0; tree < 2; tree++ {
		// Номера родителей в таблице путей зависят от порядка имён именно
		// этой файловой системы: у ASCII-псевдонимов он отличается от Joliet.
		order := []*imageEntry{root}
		for i := 0; i < len(order); i++ {
			d := order[i]
			d.sorted[tree] = slices.Clone(d.children)
			slices.SortFunc(d.sorted[tree], func(a, b *imageEntry) int { return bytes.Compare(a.names[tree], b.names[tree]) })
			for _, e := range d.sorted[tree] {
				if e.info.IsDir() {
					order = append(order, e)
					e.index[tree] = uint16(len(order))
				}
			}
		}
		plan.ordered[tree] = order
		for _, dir := range plan.dirs {
			n := len(dir.names[tree])
			if dir == root {
				n = 1
			}
			plan.tableSize[tree] += uint32(8 + n + n%2)
		}
		for order := 0; order < 2; order++ {
			plan.table[tree][order] = uint32(next)
			next += blocks(int64(plan.tableSize[tree]))
		}
		for _, dir := range plan.dirs {
			dir.dirs[tree] = uint32(next)
			dir.sizes[tree] = directoryRecords(dir, tree, nil)
			next += int64(dir.sizes[tree]) / sector
		}
	}
	for _, file := range plan.files {
		file.data = uint32(next)
		next += blocks(file.info.Size())
		if next > 0xffffffff {
			return nil, fmt.Errorf("образ превышает адресное пространство ISO 9660")
		}
	}
	plan.sectors = uint32(next)
	return plan, nil
}
