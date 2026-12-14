// Планирует CAB-папки (независимые потоки кодека) и собирает таблицу CFFILE.
// Мелкие записи остаются целыми внутри блока MSZIP; крупные передаются потоково.
package cab

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"unicode/utf8"
)

const blockSize = 32 << 10
const maxBlocks = 65535

var le = binary.LittleEndian

type member struct {
	path, name        string
	size, offset      uint32
	date, clock, attr uint16
}
type folder struct {
	files []member
	size  int64
}

func plan(source string, skipEmpty bool) ([]folder, []byte, error) {
	var items []member
	err := filepath.WalkDir(source, func(p string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if d.IsDir() {
			if p != source && !skipEmpty {
				children, e := os.Open(p)
				if e != nil {
					return e
				}
				names, e := children.Readdirnames(1)
				children.Close()
				if e != nil && e != io.EOF {
					return e
				}
				if len(names) == 0 {
					return fmt.Errorf("CAB не сохраняет пустые папки. Выберите ZIP или 7z для сохранения папки %s", p)
				}
			}
			return nil
		}
		info, err := d.Info()
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() || info.Size() > int64(blockSize)*maxBlocks {
			return fmt.Errorf("тип или размер файла не поддерживается CAB: %s", p)
		}
		name, err := filepath.Rel(source, p)
		if err != nil {
			return err
		}
		if name == "." {
			name = filepath.Base(p)
		}
		name = filepath.ToSlash(name)
		if strings.ContainsAny(name, "\\:") || !utf8.ValidString(name) || len(name) > 65535 {
			return fmt.Errorf("недопустимое имя CAB: %q", name)
		}
		t := info.ModTime().Local()
		attr := uint16(0xa0)
		if info.Mode().Perm()&0222 == 0 {
			attr |= 1
		}
		items = append(items, member{path: p, name: strings.ReplaceAll(name, "/", "\\"), size: uint32(info.Size()), date: uint16((min(2107, max(1980, t.Year()))-1980)<<9 | int(t.Month())<<5 | t.Day()), clock: uint16(t.Hour()<<11 | t.Minute()<<5 | t.Second()/2), attr: attr})
		if len(items) > 65535 {
			return fmt.Errorf("слишком много файлов для одного CAB")
		}
		return nil
	})
	if err != nil {
		return nil, nil, err
	}
	if len(items) == 0 {
		return nil, nil, fmt.Errorf("в каталоге нет файлов")
	}
	sort.SliceStable(items, func(i, j int) bool {
		largeI, largeJ := items[i].size > blockSize, items[j].size > blockSize
		if largeI != largeJ {
			return largeI
		}
		if largeI {
			return items[i].size > items[j].size
		}
		return items[i].name < items[j].name
	})
	var folders []folder
	// Соседние малые файлы занимают один блок без дополнения нулями.
	for _, m := range items {
		if len(folders) == 0 || folders[len(folders)-1].size+int64(m.size) > blockSize {
			folders = append(folders, folder{})
		}
		g := &folders[len(folders)-1]
		m.offset = uint32(g.size)
		g.files = append(g.files, m)
		g.size += int64(m.size)
	}
	if len(folders) > 0xfffd {
		return nil, nil, fmt.Errorf("слишком много CAB-папок")
	}
	var table bytes.Buffer
	for i, g := range folders {
		for _, m := range g.files {
			var row [16]byte
			le.PutUint32(row[:], m.size)
			le.PutUint32(row[4:], m.offset)
			le.PutUint16(row[8:], uint16(i))
			le.PutUint16(row[10:], m.date)
			le.PutUint16(row[12:], m.clock)
			le.PutUint16(row[14:], m.attr)
			table.Write(row[:])
			table.WriteString(m.name)
			table.WriteByte(0)
		}
	}
	return folders, table.Bytes(), nil
}
