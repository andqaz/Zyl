//go:build linux || darwin

// Публикует извлечённые файлы с объединением каталогов. Решение при коллизии
// приходит от нативного диалога по тому же закрываемому каналу, что и отмена.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"golang.org/x/sys/unix"
	"io/fs"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/publish"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
	"zyl/internal/zipname"
)

func selectionCommand(archive, dest, manifest, stage, cp, volume string) ([]string, error) {
	data, err := os.ReadFile(manifest)
	if err != nil {
		return nil, err
	}
	var edits []batchEdit
	if err = json.Unmarshal(data, &edits); err != nil {
		return nil, err
	}
	var names []string
	for _, e := range edits {
		if !batchName(e.Name) {
			return nil, fmt.Errorf("invalid member %q", e.Name)
		}
		name := e.Name
		if volume != "" {
			name = volume + "/" + name
		}
		names = append(names, name)
	}
	if len(names) == 0 {
		return nil, fmt.Errorf("empty selection")
	}
	list := filepath.Join(stage, "selection")
	if err = os.WriteFile(list, []byte(strings.Join(names, "\n")+"\n"), 0600); err != nil {
		return nil, err
	}
	args := []string{"x", "-y", "-spd", "-ssc", "-sccUTF-8", "-scsUTF-8", "-bsp1", "-bso0", "-i@" + list, "-o" + dest}
	if tarstream.Detect(archive) == ".zip" {
		if cp == "0" {
			detected, err := zipname.DetectFile(archive)
			if err != nil {
				return nil, err
			}
			cp = strconv.FormatUint(uint64(detected), 10)
		}
		if cp != "0" {
			args = append(args, "-mcp="+cp)
		}
	}
	return append(args, "--", archive), nil
}

// singleFileParent ищет единственный обычный файл в цепочке каталогов.
// Пустые каталоги и ссылки являются самостоятельными записями архива.
func singleFileParent(stage string, entries []os.DirEntry) (string, error) {
	for len(entries) == 1 {
		entry := entries[0]
		if entry.Type().IsRegular() {
			return stage, nil
		}
		if !entry.IsDir() {
			break
		}
		stage = filepath.Join(stage, entry.Name())
		var err error
		entries, err = os.ReadDir(stage)
		if err != nil {
			return "", err
		}
	}
	return "", nil
}

func mergeExtract(stage, target, source string, selected bool, answers <-chan string, stop <-chan struct{}) error {
	entries, err := os.ReadDir(stage)
	if err != nil {
		return err
	}
	mergeContents := selected
	if !selected && os.Getenv("ZYL_ROOT") != "UseArchiveName" {
		parent, err := singleFileParent(stage, entries)
		if err != nil {
			return err
		}
		if parent != "" {
			stage = parent
			target = filepath.Dir(target)
			mergeContents = true
		}
	}
	separateFolder := false
	base := filepath.Base(target)
	if !mergeContents && base == strings.TrimSuffix(filepath.Base(source), filepath.Ext(source)) {
		ext := filepath.Ext(base)
		stem := strings.TrimSuffix(base, ext)
		matchesFile := len(entries) == 1 && !entries[0].IsDir() && entries[0].Name() == base
		if ext != "" && stem != "" && stem != "." && stem != ".." &&
			(matchesFile || strings.EqualFold(ext, ".deb") || strings.EqualFold(ext, ".tar")) {
			target = filepath.Join(filepath.Dir(target), stem)
			separateFolder = true
		}
	}
	if !mergeContents && !separateFolder && os.Getenv("ZYL_ROOT") != "UseArchiveName" && len(entries) == 1 && entries[0].IsDir() {
		target = filepath.Join(filepath.Dir(target), entries[0].Name())
		stage = filepath.Join(stage, entries[0].Name())
	}
	// Родитель выбран в системном диалоге. Сам корень и каждый вложенный
	// каталог открываем без перехода по символическим ссылкам.
	if !mergeContents {
		select {
		case <-stop:
			return fmt.Errorf("cancelled")
		default:
		}
		if err = publish.Move(stage, target); err == nil {
			return nil
		} else if errors.Is(err, fs.ErrExist) || errors.Is(err, unix.ENOTDIR) {
			// При распаковке package.deb.zip имя будущего каталога может
			// принадлежать исходному DEB. Публикуем дерево под свободным именем.
			if info, statErr := os.Lstat(target); separateFolder || (statErr == nil && info.Mode().IsRegular()) {
				for i := 2; ; i++ {
					select {
					case <-stop:
						return fmt.Errorf("cancelled")
					default:
					}
					next := fmt.Sprintf("%s (%d)", target, i)
					if moveErr := publish.Move(stage, next); !errors.Is(moveErr, fs.ErrExist) {
						return moveErr
					}
				}
			}
		} else {
			return err
		}
	}
	if err = os.Mkdir(target, 0755); err != nil && !errors.Is(err, fs.ErrExist) {
		return err
	}
	fd, err := unix.Open(target, unix.O_DIRECTORY|unix.O_NOFOLLOW|unix.O_RDONLY|unix.O_CLOEXEC, 0)
	if err != nil {
		return err
	}
	defer unix.Close(fd)
	policy := os.Getenv("ZYL_CONFLICT")
	return filepath.WalkDir(stage, func(path string, e fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if path == stage {
			return nil
		}
		select {
		case <-stop:
			return fmt.Errorf("cancelled")
		default:
		}
		rel, err := filepath.Rel(stage, path)
		if err != nil {
			return err
		}
		parent, err := unix.Dup(fd)
		if err != nil {
			return err
		}
		defer func() { unix.Close(parent) }()
		components := strings.Split(rel, "/")
		for _, dir := range components[:len(components)-1] {
			next, err := unix.Openat(parent, dir, unix.O_DIRECTORY|unix.O_NOFOLLOW|unix.O_RDONLY|unix.O_CLOEXEC, 0)
			if err != nil {
				return err
			}
			unix.Close(parent)
			parent = next
		}
		out := components[len(components)-1]
		if e.IsDir() {
			err := unix.Mkdirat(parent, out, 0755)
			if errors.Is(err, fs.ErrExist) {
				var st unix.Stat_t
				err = unix.Fstatat(parent, out, &st, unix.AT_SYMLINK_NOFOLLOW)
				if err == nil && st.Mode&unix.S_IFMT != unix.S_IFDIR {
					return fmt.Errorf("directory conflict: %s", rel)
				}
			}
			return err
		}
		if e.Type()&fs.ModeSymlink != 0 {
			link, err := os.Readlink(path)
			if err != nil {
				return err
			}
			if !unpack.ValidLinkTarget(filepath.ToSlash(rel), link) {
				return fmt.Errorf("unsupported link target: %s", rel)
			}
		} else if !e.Type().IsRegular() {
			return fmt.Errorf("unsupported entry: %s", rel)
		}
		if err = publish.MoveAt(path, parent, out); err == nil {
			return nil
		}
		if !errors.Is(err, fs.ErrExist) {
			return err
		}
		action := policy
		if action == "" || action == "ConflictAsk" {
			fmt.Printf("CONFLICT %s\n", strings.Map(func(r rune) rune {
				if r < ' ' {
					return ' '
				}
				return r
			}, rel))
			select {
			case <-stop:
				return fmt.Errorf("cancelled")
			case answer := <-answers:
				action = strings.TrimSuffix(answer, " ALL")
				if action != answer {
					policy = action
				}
			}
		}
		switch action {
		case "ConflictSkip":
			return nil
		case "ConflictReplace":
			existing, err := os.Lstat(filepath.Join(target, rel))
			if err != nil {
				return err
			}
			original, err := os.Stat(source)
			if err != nil {
				return err
			}
			if !os.SameFile(existing, original) {
				return unix.Renameat(unix.AT_FDCWD, path, parent, out)
			}
			// Входной архив сохраняется даже при автоматической замене.
			fallthrough
		case "ConflictBoth":
			ext := filepath.Ext(out)
			for i := 2; ; i++ {
				next := fmt.Sprintf("%s (%d)%s", strings.TrimSuffix(out, ext), i, ext)
				err := publish.MoveAt(path, parent, next)
				if !errors.Is(err, fs.ErrExist) {
					return err
				}
			}
		default:
			return fmt.Errorf("invalid conflict choice")
		}
	})
}

// Для перетаскивания наружу сохраняем дерево относительно просматриваемой
// папки; внутренние имена остаются полными до завершения декодирования.
func exportPrefix(manifest string) (string, error) {
	data, err := os.ReadFile(manifest)
	if err != nil {
		return "", err
	}
	var edits []batchEdit
	if err = json.Unmarshal(data, &edits); err != nil {
		return "", err
	}
	if len(edits) == 0 {
		return "", fmt.Errorf("empty export")
	}
	dir := filepath.Dir(edits[0].Name)
	for _, e := range edits {
		if !batchName(e.Name) || filepath.Dir(e.Name) != dir {
			return "", fmt.Errorf("selection spans folders")
		}
	}
	return dir, nil
}
