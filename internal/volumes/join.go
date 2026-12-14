// Сборка последовательности томов для штатных декодеров Zyl.
// Открывает только один входной том за раз, независимо от размера серии.
package volumes

import (
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
)

func openPart(path string, firstSize int64, last bool) (*os.File, int64, error) {
	info, err := os.Lstat(path)
	if err != nil {
		return nil, 0, fmt.Errorf("не удалось прочитать том %s: %w", filepath.Base(path), err)
	}
	size := info.Size()
	if !info.Mode().IsRegular() || size == 0 || (firstSize != 0 && (size > firstSize || (!last && size != firstSize))) {
		return nil, 0, fmt.Errorf("повреждён том %s", filepath.Base(path))
	}
	f, err := os.Open(path)
	if err != nil {
		return nil, 0, err
	}
	opened, err := f.Stat()
	if err != nil || !os.SameFile(info, opened) {
		return nil, 0, errors.Join(err, os.ErrInvalid, f.Close())
	}
	return f, size, nil
}

func appendPart(out *os.File, path string, firstSize int64, last bool) (int64, error) {
	f, size, err := openPart(path, firstSize, last)
	if err != nil {
		return 0, err
	}
	defer f.Close()
	n, err := io.Copy(out, f)
	if err == nil && n != size {
		err = io.ErrUnexpectedEOF
	}
	return n, err
}

// Join собирает контейнер во временном каталоге назначения. При ошибке
// удаляет незавершённый файл. Готовый файл удаляет вызывающая команда.
func Join(path, dir string) (string, error) {
	base, ok := Base(path)
	if !ok {
		return "", fmt.Errorf("неизвестное имя тома")
	}
	if _, err := os.Lstat(path); err != nil {
		return "", err
	}
	count, err := countParts(base)
	if err != nil {
		return "", err
	}
	if count == 0 {
		return "", fmt.Errorf("нет томов %s", base)
	}
	out, err := os.CreateTemp(dir, ".zyl-join-*"+filepath.Ext(base))
	if err != nil {
		return "", err
	}
	var first int64
	for i := 1; i <= count; i++ {
		var size int64
		size, err = appendPart(out, part(base, i), first, i == count)
		if err != nil {
			break
		}
		if i == 1 {
			first = size
		}
	}
	if err = errors.Join(err, out.Close()); err != nil {
		return "", errors.Join(err, os.Remove(out.Name()))
	}
	return out.Name(), nil
}
