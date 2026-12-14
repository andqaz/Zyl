// Внутренняя команда WinUI для перепаковки ZIP без временного дерева.
// Неподдерживаемый профиль явно передаётся штатному маршруту извлечения.
// Ошибки уже начатого кодирования не маскируются повторным запуском.
package main

import (
	"archive/zip"
	"compress/bzip2"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"runtime/debug"
	"strconv"
	"strings"
	"zyl/internal/fastzip"
	"zyl/internal/fileprogress"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/zipname"
)

const zipBzip2 = 12

const maxRepackFiles = 131072

// Оба формата проверяются до передачи имён кодировщику Windows.
type repackIndex struct {
	seen  map[string]bool
	bytes int
}

func (index *repackIndex) add(name string) bool {
	index.bytes += len(name)
	if index.bytes > 8<<20 {
		return false
	}
	key := strings.TrimSuffix(name, "/")
	if !fs.ValidPath(key) || key == "." || strings.ContainsAny(key, "\\:\x00") || len(name) > 32767 {
		return false
	}
	if _, err := filepath.Localize(key); err != nil {
		return false
	}
	dir := strings.HasSuffix(name, "/")
	key = strings.ToUpper(key)
	if _, ok := index.seen[key]; ok {
		return false
	}
	index.seen[key] = dir
	return len(index.seen) <= maxRepackFiles
}

func (index *repackIndex) validParents() bool {
	for name := range index.seen {
		for i := strings.IndexByte(name, '/'); i >= 0; {
			if dir, ok := index.seen[name[:i]]; ok && !dir {
				return false
			}
			j := strings.IndexByte(name[i+1:], '/')
			if j < 0 {
				break
			}
			i += j + 1
		}
	}
	return true
}

func directEntries(files []*zip.File, seven bool) bool {
	if len(files) == 0 || len(files) > maxRepackFiles {
		return false
	}
	cp := zipname.Detect(files)
	index := repackIndex{seen: make(map[string]bool, len(files))}
	var total uint64
	for _, f := range files {
		if f.Flags&1 != 0 || (f.Method != zip.Store && f.Method != zip.Deflate && f.Method != zipBzip2) || f.UncompressedSize64 > (1<<63-1)-total {
			return false
		}
		name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
		if err != nil || !index.add(name) {
			return false
		}
		dir := strings.HasSuffix(name, "/")
		if dir != f.Mode().IsDir() || (!dir && !f.Mode().IsRegular()) || (dir && (f.UncompressedSize64 != 0 || f.CRC32 != 0)) {
			return false
		}
		f.Name = name
		total += f.UncompressedSize64
	}
	return (!seven || total > 0) && index.validParents()
}

func repackZIP(args []string) error {
	if len(args) != 3 {
		return fmt.Errorf("repack-zip INPUT OUTPUT LEVEL")
	}
	level, err := strconv.Atoi(args[2])
	ext := filepath.Ext(args[1])
	if err != nil || (level != 1 && level != 5 && level != 9) || (ext != ".zip" && ext != ".7z") {
		return fmt.Errorf("неверные параметры конвертации")
	}
	reader, err := zip.OpenReader(args[0])
	if err == zip.ErrFormat {
		return fmt.Errorf("ZYL_REPACK_FALLBACK")
	}
	if err != nil {
		return err
	}
	defer reader.Close()
	reader.RegisterDecompressor(zipBzip2, func(r io.Reader) io.ReadCloser { return io.NopCloser(bzip2.NewReader(r)) })
	// Два центральных каталога остаются живыми до закрытия ZIP. На малом
	// профиле чаще освобождаем промежуточные буферы, уважая настройку GOGC.
	if len(reader.File) >= 32768 && (ext == ".7z" || runtime.GOMAXPROCS(0) <= 2) && os.Getenv("GOGC") == "" {
		budget := 60
		if ext == ".7z" {
			budget = 25
		}
		previous := debug.SetGCPercent(budget)
		defer debug.SetGCPercent(previous)
	}
	if (ext == ".7z" && (level != 1 || runtime.GOOS != "windows")) || !directEntries(reader.File, ext == ".7z") {
		return fmt.Errorf("ZYL_REPACK_FALLBACK")
	}
	return writeConversion(args[1], func(out *os.File) error {
		if ext == ".zip" {
			return fastzip.Repack(out, reader.File, level, printPackProgress)
		}
		return feedSeven(out, zipPlan(reader.File))
	})
}

func writeConversion(dest string, encode func(*os.File) error) error {
	ext := filepath.Ext(dest)
	fileprogress.Enable()
	defer fileprogress.Disable()
	out, err := os.CreateTemp(filepath.Dir(dest), ".zyl-convert-*"+ext)
	if err != nil {
		return err
	}
	path := out.Name()
	defer os.Remove(path)
	err = encode(out)
	end := out.Close()
	if err != nil {
		return err
	}
	if end != nil {
		return end
	}
	if err = sevenzip.ReadArchive(path, "t", "-bso0", "-bsp0", "--", path); err != nil {
		return err
	}
	if err := publish.Move(path, dest); err != nil {
		return err
	}
	printPackProgress(100)
	return nil
}
