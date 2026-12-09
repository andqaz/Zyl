// Получает каталог образов дисков и совместимых вариантов CAB через полный движок 7-Zip.
// Этим путём обрабатываются наборы томов и старые имена в системной кодировке.
package main

import (
	"bufio"
	"os"
	"os/exec"
	"strconv"
	"strings"
	"zyl/internal/sevenzip"
)

func engineCatalog(path string) ([]memberInfo, error) {
	engine, err := sevenzip.FullEngine()
	if err != nil {
		return nil, err
	}
	cmd := exec.Command(engine, "l", "-ba", "-slt", "-sccUTF-8", "--", path)
	cmd.Stderr = os.Stderr
	pipe, err := cmd.StdoutPipe()
	if err != nil {
		return nil, err
	}
	if err = cmd.Start(); err != nil {
		return nil, err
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
	for scan.Scan() {
		line := scan.Text()
		if line == "" {
			flush()
			continue
		}
		key, value, ok := strings.Cut(line, " = ")
		if !ok {
			continue
		}
		switch key {
		case "Path":
			flush()
			current.Name = strings.ReplaceAll(value, "\\", "/")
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
		return nil, err
	}
	if waitErr != nil {
		return nil, waitErr
	}
	return entries, nil
}
