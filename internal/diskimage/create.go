// Пакет diskimage записывает файловую систему ISO/Joliet и при необходимости
// оборачивает тот же поток в контейнер UDIF. Публикацией результата управляет pack.
package diskimage

import (
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"

	"zyl/internal/sourcebytes"
)

// Readable определяет расширения для чтения образов. Фактический формат
// контейнера IMG проверяет декодер при открытии.
func Readable(path string) bool {
	ext := filepath.Ext(path)
	return Supported(path) || strings.EqualFold(ext, ".img") || strings.EqualFold(ext, ".wim")
}

// Supported определяет форматы, доступные для создания образов.
func Supported(path string) bool {
	switch strings.ToLower(filepath.Ext(path)) {
	case ".iso", ".dmg":
		return true
	}
	return false
}

// Create записывает дерево source в новый файл target. Вызывающий код удаляет
// промежуточный файл при любой ошибке создания образа или записи его каталога.
func Create(source, target string, workers int, report func(int)) error {
	dmg := strings.EqualFold(filepath.Ext(target), ".dmg")
	if dmg && runtime.GOOS == "darwin" {
		return createMacDMG(source, target, report)
	}
	f, err := os.OpenFile(target, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return err
	}
	defer f.Close()
	var out io.Writer = f
	checksum := crc32.NewIEEE()
	if dmg {
		out = io.MultiWriter(f, checksum)
	}
	if runtime.GOOS == "windows" || hasLiteralISOVersion(source) {
		err = writeISO(source, out, workers, report)
	} else {
		err = writeUnixISO(source, out, report)
	}
	if err != nil {
		return err
	}
	if dmg {
		size, err := f.Seek(0, io.SeekCurrent)
		if err != nil {
			return err
		}
		if err = finishUDIF(f, size, checksum.Sum32()); err != nil {
			return err
		}
	}
	return f.Close()
}

// libarchive interprets a trailing ;1 as an ISO record version. Select the
// Joliet writer that escapes literal version suffixes for these inputs.
func hasLiteralISOVersion(source string) bool {
	found := false
	_ = filepath.WalkDir(source, func(path string, entry os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if strings.HasSuffix(entry.Name(), ";1") {
			found = true
			return filepath.SkipAll
		}
		return nil
	})
	return found
}

func writeUnixISO(source string, out io.Writer, report func(int)) error {
	tool := "bsdtar"
	if runtime.GOOS == "darwin" {
		tool = "/usr/bin/tar"
	}
	info, err := os.Stat(source)
	if err != nil {
		return err
	}
	dir, entry := source, "."
	if !info.IsDir() {
		dir, entry = filepath.Dir(source), filepath.Base(source)
	}
	if report != nil {
		total, err := sourcebytes.Count(source)
		if err != nil {
			return err
		}
		out = &progressWriter{out: out, total: total, report: report}
	}
	// Level 3 позволяет хранить файлы более 4 ГиБ в нескольких экстентах.
	cmd := exec.Command(tool, "--format", "iso9660", "--options", "iso9660:iso-level=3,iso9660:joliet=long", "-cf", "-", "-C", dir, "--", entry)
	cmd.Stderr = os.Stderr
	cmd.Stdout = out
	if err := cmd.Run(); err != nil {
		return fmt.Errorf("создание ISO через %s: %w", tool, err)
	}
	return nil
}
