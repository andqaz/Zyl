// Запись выбранных изменений в ZIP, включая сохранение пустых каталогов.
// Принимает проверенный план от updateZIP, не управляет публикацией файла.
package main

import (
	"archive/zip"
	"io"
	"os"
	"sort"
	"strings"

	"zyl/internal/fastzip"
	"zyl/internal/unpack"
	"zyl/internal/zipname"
)

// Сохранённые блоки переносятся как есть. Неявные папки после удаления
// последнего файла материализуются, если их не выбрали к удалению.
func writeZIPChanges(src string, root *os.Root, actions map[string]zipAction, cp uint, out io.Writer) error {
	z, file, err := unpack.OpenComparisonZIP(src)
	if err != nil {
		return err
	}
	defer file.Close()
	buf := make([]byte, 32<<10)
	writer := zip.NewWriter(out)
	if err = writer.SetComment(z.Comment); err != nil {
		return err
	}
	missingDirs := map[string]bool{}
	kept := map[string]bool{}
	for _, f := range z.File {
		if f.Flags&1 != 0 {
			return zip.ErrFormat
		}
		name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil {
			return err
		}
		name = strings.ReplaceAll(name, "\\", "/")
		if f.Mode().IsDir() {
			name = strings.TrimSuffix(name, "/") + "/"
		}
		if actions[name] == deleteZIP {
			if i := strings.LastIndexByte(strings.TrimSuffix(name, "/"), '/'); i >= 0 {
				missingDirs[name[:i+1]] = true
			}
			continue
		}
		kept[name] = true
		if actions[name] == replaceZIP {
			if err = writeSelected(writer, root, name, f); err != nil {
				return err
			}
		} else if err = fastzip.CopyRawEntryBuffer(writer, f, buf); err != nil {
			return err
		}
	}
	var added []string
	for name, a := range actions {
		if a == addZIP {
			added = append(added, name)
			kept[name] = true
		}
		if a == deleteZIP && strings.HasSuffix(name, "/") {
			if i := strings.LastIndexByte(name[:len(name)-1], '/'); i >= 0 {
				missingDirs[name[:i+1]] = true
			}
		}
	}
	sort.Strings(added)
	for _, name := range added {
		if err = writeSelected(writer, root, name, nil); err != nil {
			return err
		}
	}
	for name := range kept {
		for i := strings.IndexByte(name, '/'); i >= 0; {
			delete(missingDirs, name[:i+1])
			next := strings.IndexByte(name[i+1:], '/')
			if next < 0 {
				break
			}
			i += next + 1
		}
	}
	for name := range missingDirs {
		if actions[name] != deleteZIP {
			if _, err = writer.Create(name); err != nil {
				return err
			}
		}
	}
	return writer.Close()
}

func writeSelected(w *zip.Writer, root *os.Root, name string, original *zip.File) error {
	f, err := root.Open(strings.TrimSuffix(name, "/"))
	if err != nil {
		return err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return err
	}
	if info.IsDir() != strings.HasSuffix(name, "/") || (!info.IsDir() && !info.Mode().IsRegular()) {
		return changedDuringScan(name)
	}
	h, err := zip.FileInfoHeader(info)
	if err != nil {
		return err
	}
	h.Name = name
	h.Method = zip.Deflate
	if original != nil {
		h.SetMode(original.Mode())
		h.Comment, err = zipname.Comment(&original.FileHeader)
		if err != nil {
			return err
		}
	}
	dest, err := w.CreateHeader(h)
	if err != nil || info.IsDir() {
		return err
	}
	_, err = io.Copy(dest, f)
	return err
}
