// Распаковка одиночного потока в новый файл. Временный файл находится на томе
// назначения и публикуется только после успешной проверки потока декодером.
package main

import (
	"archive/tar"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
)

func decompressFile(source, target, format string, workers int, report func(int)) error {
	format = tarstream.SingleFormat(format)
	if format == "" {
		return fmt.Errorf("ожидается .gz (.gzip), .xz, .zst, .bz2 или .lz4")
	}
	if _, err := os.Lstat(target); err == nil {
		return fmt.Errorf("файл уже существует: %s", target)
	} else if !os.IsNotExist(err) {
		return err
	}
	temp, err := os.CreateTemp(filepath.Dir(target), ".zyl-stream-*")
	if err != nil {
		return err
	}
	defer os.Remove(temp.Name())
	err = errors.Join(tarstream.SingleFile(source, temp, format, false, workers, 1, report), temp.Close())
	if err != nil {
		return err
	}
	return publish.Move(temp.Name(), target)
}

// Размер произвольного многокадрового потока становится известен после EOF.
// Считаем байты без создания временной распакованной копии для каталога.
type streamSize uint64

func (s *streamSize) Write(p []byte) (int, error) { *s += streamSize(len(p)); return len(p), nil }

func singleMember(path, format string) (memberInfo, error) {
	name, err := tarstream.SingleName(path)
	if err != nil {
		return memberInfo{}, err
	}
	var size streamSize
	err = tarstream.SingleFile(path, &size, format, false, 0, 1, nil)
	return memberInfo{Name: name, Size: uint64(size)}, err
}

func readSingle(path, member, format string, out io.Writer) error {
	name, err := tarstream.SingleName(path)
	if err != nil {
		return err
	}
	if name != member {
		return os.ErrNotExist
	}
	return tarstream.SingleFile(path, out, format, false, 0, 1, nil)
}

func checkStream(path string) error {
	format := tarstream.Detect(path)
	if tarstream.Format(format) != "" {
		return tarstream.Visit(path, func(*tar.Header, io.Reader) error { return nil })
	}
	if tarstream.SingleFormat(format) == "" {
		return sevenzip.Run("", "t", "-bso0", "-bsp1", "-sccUTF-8", "-spd", "--", path)
	}
	_, err := singleMember(path, format)
	return err
}
