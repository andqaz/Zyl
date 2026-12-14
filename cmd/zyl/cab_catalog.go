// Получает каталог образов дисков и совместимых вариантов CAB через полный движок 7-Zip.
// Этим путём обрабатываются наборы томов и старые имена в системной кодировке.
package main

import (
	"bufio"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"time"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
)

func engineCatalog(path string) ([]memberInfo, error) {
	entries, _, err := catalogWithVolume(path)
	return entries, err
}

// Каталог HFS содержит дополнительную запись корня тома. Отдельно возвращаем
// её имя, чтобы команды чтения могли восстановить исходный путь для 7-Zip.
func catalogWithVolume(path string) ([]memberInfo, string, error) {
	return imageListing(path, "")
}

// Для WIM фильтруем имя в движке, чтобы ради одного файла не передавать
// текстовое описание всех редакций Windows через канал процесса.
func imageListing(path, member string) ([]memberInfo, string, error) {
	inspect := runtime.GOOS == "darwin" && tarstream.Detect(path) == ".dmg"
	engine, err := sevenzip.FullEngine()
	if err != nil {
		return nil, "", err
	}
	args := []string{"l", "-slt", "-sccUTF-8"}
	if !inspect {
		args = append(args, "-ba")
	}
	if member != "" && strings.EqualFold(filepath.Ext(path), ".wim") {
		args = append(args, "-spd", "-ssc", "--", path, filepath.FromSlash(member))
	} else {
		args = append(args, "--", path)
	}
	cmd := exec.Command(engine, args...)
	cmd.Stderr = os.Stderr
	pipe, err := cmd.StdoutPipe()
	if err != nil {
		return nil, "", err
	}
	if err = cmd.Start(); err != nil {
		return nil, "", err
	}
	entries := []memberInfo{}
	var current memberInfo
	flush := func() {
		if current.Name != "" {
			entries = append(entries, current)
			current = memberInfo{}
		}
	}
	scan := bufio.NewScanner(pipe)
	scan.Buffer(make([]byte, 4096), 1<<20)
	header := inspect
	var fsType string
	for scan.Scan() {
		line := scan.Text()
		if header {
			if value, ok := strings.CutPrefix(line, "Type = "); ok {
				fsType = value
			}
			if line == "----------" {
				header = false
			}
			continue
		}
		if line == "" {
			flush()
			continue
		}
		key, value, ok := strings.Cut(line, " = ")
		if !ok {
			continue
		}
		switch key {
		case "Modified":
			if len(value) >= 10 {
				if day, err := time.Parse("2006-01-02", value[:10]); err == nil {
					current.modifiedDay = catalogDay(day)
				}
			}
		case "Path":
			flush()
			if inspect {
				current.Name = value
			} else {
				current.Name = strings.ReplaceAll(value, "\\", "/")
			}
		case "Folder":
			current.Directory = value == "+"
		case "Attributes":
			current.Directory = current.Directory || strings.HasPrefix(value, "D")
		case "Size":
			if value != "" {
				current.Size, err = strconv.ParseUint(value, 10, 64)
			}
		}
		if err != nil {
			break
		}
	}
	flush()
	if err == nil {
		err = scan.Err()
	}
	pipe.Close()
	waitErr := cmd.Wait()
	if err != nil {
		return nil, "", err
	}
	if waitErr != nil {
		return nil, "", waitErr
	}
	if inspect && fsType == "HFS" {
		return mountedCatalog(entries)
	}
	return entries, "", nil
}
