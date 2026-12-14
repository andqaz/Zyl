// Создаёт несжатые образы HFS+ на macOS. makehybrid строит том напрямую из
// дерева источника, convert оформляет UDIF. Публикуется только готовый образ.
package diskimage

import (
	"bufio"
	"bytes"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/publish"
)

func createMacDMG(source, target string, report func(int)) error {
	if _, err := os.Lstat(target); err == nil {
		return os.ErrExist
	} else if !os.IsNotExist(err) {
		return err
	}
	src, err := filepath.Abs(source)
	if err != nil {
		return err
	}
	info, err := os.Stat(src)
	if err != nil {
		return err
	}
	stage, err := os.MkdirTemp(filepath.Dir(target), ".zyl-udro-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	if !info.IsDir() {
		tree := filepath.Join(stage, "input")
		if err := os.Mkdir(tree, 0700); err != nil {
			return err
		}
		member := filepath.Join(tree, filepath.Base(src))
		if err := os.Link(src, member); err != nil {
			if output, err := exec.Command("/usr/bin/ditto", src, member).CombinedOutput(); err != nil {
				return fmt.Errorf("copy DMG input: %w: %s", err, output)
			}
		}
		src = tree
	}
	rawDir := filepath.Join(stage, "raw")
	if err := os.Mkdir(rawDir, 0700); err != nil {
		return err
	}
	raw := filepath.Join(rawDir, "volume")
	image := filepath.Join(stage, "result.dmg")
	if err := imageTask(report, 0, 80, "makehybrid", "-hfs", "-hfs-volume-name", "ZYL", "-o", raw, src); err != nil {
		return err
	}
	// makehybrid выбирает расширение по файловой системе и версии macOS.
	entries, err := os.ReadDir(rawDir)
	if err != nil {
		return err
	}
	if len(entries) != 1 || !entries[0].Type().IsRegular() {
		return fmt.Errorf("hdiutil produced no unique raw image in %s: %v", rawDir, entries)
	}
	raw = filepath.Join(rawDir, entries[0].Name())
	if err := imageTask(report, 80, 99, "convert", raw, "-format", "UDRO", "-o", image); err != nil {
		return err
	}
	return publish.Move(image, target)
}

// Переводит проценты hdiutil в диапазон этапа. stderr сохраняет исходную
// диагностику утилиты, а статус завершения проверяется даже без вывода прогресса.
func imageTask(report func(int), start, end int, args ...string) error {
	if report != nil && args[0] == "convert" {
		args = append(args, "-puppetstrings")
	}
	cmd := exec.Command("/usr/bin/hdiutil", args...)
	var diagnostic bytes.Buffer
	cmd.Stderr = &diagnostic
	if report == nil {
		if err := cmd.Run(); err != nil {
			return fmt.Errorf("hdiutil %s: %w: %s", args[0], err, diagnostic.String())
		}
		return nil
	}
	pipe, err := cmd.StdoutPipe()
	if err != nil {
		return err
	}
	if err := cmd.Start(); err != nil {
		return err
	}
	scan := bufio.NewScanner(pipe)
	last := start
	for scan.Scan() {
		if part, ok := strings.CutPrefix(strings.TrimSpace(scan.Text()), "PERCENT:"); ok {
			if v, err := strconv.ParseFloat(strings.TrimSpace(part), 64); err == nil && v >= 0 && v <= 100 {
				pct := start + int(float64(end-start)*v/100)
				if pct > last {
					report(pct)
					last = pct
				}
			}
		}
	}
	if scan.Err() != nil {
		_ = pipe.Close()
	}
	if err := cmd.Wait(); err != nil {
		return fmt.Errorf("hdiutil %s: %w: %s", args[0], err, diagnostic.String())
	}
	if err := scan.Err(); err != nil {
		return err
	}
	if last < end {
		report(end)
	}
	return nil
}
