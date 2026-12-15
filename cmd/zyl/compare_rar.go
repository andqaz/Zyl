// Сверка томов RAR. Декодер сам определяет схему нумерации.
// Запоминаем идентификаторы именно открытых файлов для проверки перед отчётом.
package main

import (
	"crypto/sha256"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	rar "github.com/nwaples/rardecode/v2"
)

type rarSources map[string]os.FileInfo

// Open передаёт декодеру обычный файл и фиксирует его состояние до чтения.
func (parts rarSources) Open(path string) (fs.File, error) {
	info, err := os.Lstat(path)
	if err != nil {
		return nil, err
	}
	if !info.Mode().IsRegular() {
		return nil, fmt.Errorf("недопустимый том %s", filepath.Base(path))
	}
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	current, err := f.Stat()
	if err != nil {
		return nil, errors.Join(err, f.Close())
	}
	prev := parts[path]
	if !os.SameFile(info, current) || (prev != nil && (!os.SameFile(prev, current) || !sameMetadata(prev, current))) {
		return nil, errors.Join(changedDuringScan(path), f.Close())
	}
	parts[path] = current
	return f, nil
}

func hashRAR(path, pass string, parts rarSources) (map[string][sha256.Size]byte, error) {
	scan := func(src string) (map[string][sha256.Size]byte, error) {
		return archiveHashes(func(emit func(sevenMember) error) error { return readRARMembers(src, false, false, pass, parts, emit) })
	}
	first := firstRARPart(path)
	if first == path {
		return scan(path)
	}
	// Отдельный архив тоже может называться part2.rar. Переходим к
	// первому тому только после подтверждения номера самим декодером.
	if strings.EqualFold(filepath.Ext(path), ".rar") {
		sums, err := scan(path)
		if !errors.Is(err, rar.ErrBadVolumeNumber) {
			return sums, err
		}
	}
	selected := parts[path]
	clear(parts)
	sums, err := scan(first)
	if err != nil {
		return nil, err
	}
	for _, v := range parts {
		if os.SameFile(selected, v) && sameMetadata(selected, v) {
			return sums, nil
		}
	}
	return nil, fmt.Errorf("выбранный том не входит в архив %s", filepath.Base(first))
}

func firstRARPart(path string) string {
	ext := filepath.Ext(path)
	base := strings.TrimSuffix(path, ext)
	if len(ext) == 4 && (ext[1] == 'r' || ext[1] == 'R') && ext[2] >= '0' && ext[2] <= '9' && ext[3] >= '0' && ext[3] <= '9' {
		if ext[1] == 'R' {
			return base + ".RAR"
		}
		return base + ".rar"
	}
	suffix := filepath.Ext(base)
	if !strings.EqualFold(ext, ".rar") || len(suffix) <= 5 || !strings.EqualFold(suffix[:5], ".part") {
		return path
	}
	digits := suffix[5:]
	n, err := strconv.Atoi(digits)
	if err != nil || n < 2 {
		return path
	}
	return strings.TrimSuffix(base, digits) + strings.Repeat("0", len(digits)-1) + "1" + ext
}
