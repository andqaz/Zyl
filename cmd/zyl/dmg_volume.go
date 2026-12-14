// Преобразует пути 7-Zip внутри HFS в пути от точки подключения. Имя
// пользовательской папки, даже совпадающее с меткой тома, остаётся частью пути.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
)

func mountedCatalog(entries []memberInfo) ([]memberInfo, string, error) {
	volume := ""
	for _, e := range entries {
		if strings.Contains(e.Name, "/") {
			continue
		}
		if !e.Directory || volume != "" || !filepath.IsLocal(e.Name) || e.Name == "." {
			return nil, "", fmt.Errorf("invalid HFS volume root %q", e.Name)
		}
		volume = e.Name
	}
	if volume == "" {
		return nil, "", fmt.Errorf("missing HFS volume root")
	}
	result := entries[:0]
	for _, e := range entries {
		if e.Name == volume {
			continue
		}
		name, ok := strings.CutPrefix(e.Name, volume+"/")
		if !ok || name == "" {
			return nil, "", fmt.Errorf("unexpected HFS path %q", e.Name)
		}
		e.Name = name
		result = append(result, e)
	}
	return result, volume, nil
}

func dmgVolume(archive string) (string, error) {
	if runtime.GOOS != "darwin" || tarstream.Detect(archive) != ".dmg" {
		return "", nil
	}
	_, root, err := catalogWithVolume(archive)
	return root, err
}

// Проверяем фактически созданный каталог перед публикацией. Имена файлов
// и их Unicode-представление остаются такими, какими их записал декодер.
func volumeOutput(stage, volume string) (string, error) {
	if volume == "" {
		return stage, nil
	}
	roots, err := os.ReadDir(stage)
	if err != nil {
		return "", err
	}
	if len(roots) != 1 || !roots[0].IsDir() {
		return "", fmt.Errorf("unexpected extracted HFS root")
	}
	candidate := filepath.Join(stage, volume)
	info, err := os.Lstat(candidate)
	if err != nil || !info.IsDir() {
		return "", fmt.Errorf("missing extracted HFS volume %q", volume)
	}
	return candidate, nil
}

// Список UTF-8 передаёт имя из каталога HFS без преобразования аргументов
// командной строки системной сборкой 7-Zip в macOS.
func readHFSMember(archive, name string) error {
	if strings.ContainsAny(name, "\r\n") {
		return fmt.Errorf("имя не представимо в списке 7-Zip: %q", name)
	}
	list, err := os.CreateTemp("", "zyl-hfs-members-*")
	if err != nil {
		return err
	}
	defer os.Remove(list.Name())
	_, err = list.WriteString(name + "\n")
	closeErr := list.Close()
	if err != nil {
		return err
	}
	if closeErr != nil {
		return closeErr
	}
	return sevenzip.ReadArchive(archive, "x", "-so", "-spd", "-ssc", "-bso0", "-bsp0", "-scsUTF-8", "-i@"+list.Name(), "--", archive)
}
