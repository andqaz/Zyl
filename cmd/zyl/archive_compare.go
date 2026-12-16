// Сравнивает содержимое архива с папкой без извлечения на диск.
// Использует декодеры конвертации и общий отчёт SHA-256 для WinUI и CLI.
package main

import (
	"bufio"
	"crypto/sha256"
	"errors"
	"flag"
	"fmt"
	"io"
	"io/fs"
	"math"
	"os"
	"path/filepath"
	"strings"

	sz "github.com/bodgit/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/volumes"
)

// compareArchive передаёт в отчёт только проверенные относительные имена.
// Архив внутри выбранной папки исключается из результата, как и файл манифеста.
func compareArchive(out io.Writer, args []string) error {
	flags := flag.NewFlagSet("compare", flag.ContinueOnError)
	plan := flags.String("plan", "", "сохранить план обновления обычного ZIP")
	password := flags.Bool("password", false, "прочитать пароль из stdin")
	cp := flags.Uint("cp", 0, "кодовая страница ZIP")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 2 {
		return fmt.Errorf("zyl compare [-password] [-cp N] [-plan ПЛАН] АРХИВ КАТАЛОГ")
	}
	src, dir := flags.Arg(0), flags.Arg(1)
	info, err := os.Stat(src)
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("ожидается файл архива")
	}
	var pass string
	if *password {
		data, err := bufio.NewReaderSize(os.Stdin, 65537).ReadSlice('\n')
		if err != nil && err != io.EOF {
			return err
		}
		defer clear(data)
		pass = strings.TrimRight(string(data), "\r\n")
		if len(data) > 65536 || pass == "" || strings.ContainsAny(pass, "\r\n\x00") {
			return fmt.Errorf("некорректный пароль")
		}
	}
	return compareSource(out, src, dir, *cp, pass, *plan)
}

func compareSource(out io.Writer, src, dir string, cp uint, pass, plan string) error {
	format := tarstream.Detect(src)
	paths := []string{src}
	var parts *volumes.Reader
	winzip := false
	if base, split := volumes.Base(src); split {
		r, err := volumes.Open(src)
		if err != nil {
			return err
		}
		defer r.Close()
		parts = r
		paths = r.Paths()
		src = paths[0]
		format = strings.ToLower(filepath.Ext(base))
		if format != ".zip" && format != ".7z" {
			return fmt.Errorf("сравнение томов поддерживает ZIP и 7z")
		}
	} else if format == ".zip" || volumes.IsZipSegment(src) {
		r, err := volumes.OpenWinZIP(src)
		if err != nil {
			return err
		}
		if r != nil {
			defer r.Close()
			parts, winzip = r, true
			paths = r.Paths()
			src = paths[len(paths)-1]
			format = ".zip"
		}
	}
	originals := make(map[string]os.FileInfo, len(paths))
	for _, path := range paths {
		info, err := archiveIdentity(path)
		if err != nil {
			return err
		}
		originals[path] = info
	}
	var snapshot *zipUpdatePlan
	if plan != "" && format == ".zip" && parts == nil && pass == "" && strings.EqualFold(filepath.Ext(src), ".zip") {
		var err error
		snapshot, err = beginZIPPlan(src, plan, cp)
		if err != nil {
			return err
		}
	}
	var expected map[string][sha256.Size]byte
	var err error
	switch format {
	case ".zip":
		expected, err = hashZIP(src, parts, cp, pass, winzip)
	case ".7z":
		expected, err = archiveHashes(compareSeven(src, parts, pass))
	case ".rar":
		expected, err = hashRAR(src, pass, originals)
	case ".tar", ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz4":
		expected, err = archiveHashes(sourceScan(src, format, false, false))
	default:
		return fmt.Errorf("сравнение поддерживает ZIP, TAR, 7z и RAR")
	}
	var encrypted *sz.ReadError
	if errors.As(err, &encrypted) && encrypted.Encrypted {
		return fmt.Errorf("проверьте пароль 7z: %w", err)
	}
	if errors.Is(err, errRepackFallback) {
		return fmt.Errorf("архив требует пароль или содержит неподдерживаемые записи")
	}
	if err != nil {
		return err
	}
	return compareWithPlan(out, dir, src, expected, originals, snapshot)
}

// В Windows os.Stat может запросить идентификатор файла только при os.SameFile.
// Дескриптор фиксирует его сразу, до возможной замены архива.
func archiveIdentity(path string) (fs.FileInfo, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	return f.Stat()
}

// Сравниваем метаданные до публикации отчёта. Проверка не заменяет снимок тома.
func sameMetadata(before, after fs.FileInfo) bool {
	return after.Mode().IsRegular() && before.Size() == after.Size() && before.ModTime().Equal(after.ModTime())
}

func changedDuringScan(name string) error {
	return fmt.Errorf("файл изменился во время сверки: %s", name)
}

// archiveHashes учитывает неявные родительские папки и отличает их от
// повторных записей. Имена из архива никогда не передаются в os.Open.
func archiveHashes(scan memberScan) (map[string][sha256.Size]byte, error) {
	index := newComparisonIndex()
	buf := make([]byte, 128<<10)
	h := sha256.New()
	err := scan(func(m sevenMember) error {
		name, err := index.reserve(m)
		if err != nil || name == "" {
			return err
		}
		h.Reset()
		if err := m.transfer(h, buf); err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
		var sum [sha256.Size]byte
		h.Sum(sum[:0])
		index.sums[name] = sum
		return nil
	})
	return index.sums, err
}

type comparisonIndex struct {
	sums     map[string][sha256.Size]byte
	explicit map[string]bool
}

func newComparisonIndex() comparisonIndex {
	return comparisonIndex{make(map[string][sha256.Size]byte), make(map[string]bool)}
}

// reserve проверяет путь до передачи работнику. Пустое имя означает каталог.
func (index comparisonIndex) reserve(m sevenMember) (string, error) {
	sums, explicit := index.sums, index.explicit
	dir := m.mode.IsDir()
	name := strings.ReplaceAll(m.Name, "\\", "/")
	if dir {
		name = strings.TrimSuffix(name, "/")
	}
	if !fs.ValidPath(name) || name == "." || strings.ContainsAny(name, ":\x00") || strings.Count(name, "/") > 256 {
		return "", fmt.Errorf("некорректный путь %q", name)
	}
	if !m.mode.IsRegular() && !dir || m.UncompressedSize64 > math.MaxInt64 || dir && m.UncompressedSize64 != 0 {
		return "", errRepackFallback
	}
	for parent := name; ; {
		i := strings.LastIndexByte(parent, '/')
		if i < 0 {
			break
		}
		parent = parent[:i]
		if _, ok := sums[parent]; ok {
			return "", fmt.Errorf("файл вместо папки %q", parent)
		}
		if _, ok := sums[parent+"/"]; ok {
			break
		}
		sums[parent+"/"] = [sha256.Size]byte{}
	}
	if dir {
		if _, ok := sums[name]; ok || explicit[name] {
			return "", fmt.Errorf("конфликт имён %q", name)
		}
		explicit[name] = true
		sums[name+"/"] = [sha256.Size]byte{}
		return "", nil
	}
	_, fileExists := sums[name]
	_, dirExists := sums[name+"/"]
	if fileExists || dirExists {
		return "", fmt.Errorf("конфликт имён %q", name)
	}

	sums[name] = [sha256.Size]byte{}
	return name, nil
}
