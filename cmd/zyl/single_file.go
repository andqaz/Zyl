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
	"zyl/internal/tarstream"
)

func decompressFile(source, target string, workers int, report func(int)) error {
	format := tarstream.SingleFormat(source)
	if format == "" {
		return fmt.Errorf("ожидается .gz, .xz, .zst, .bz2 или .lz4")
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

func singleMember(path string) (memberInfo, error) {
	name, err := tarstream.SingleName(path)
	if err != nil {
		return memberInfo{}, err
	}
	var size streamSize
	err = tarstream.SingleFile(path, &size, tarstream.SingleFormat(path), false, 0, 1, nil)
	return memberInfo{Name: name, Size: uint64(size)}, err
}

func readSingle(path, member string, out io.Writer) error {
	name, err := tarstream.SingleName(path)
	if err != nil {
		return err
	}
	if name != member {
		return os.ErrNotExist
	}
	return tarstream.SingleFile(path, out, tarstream.SingleFormat(path), false, 0, 1, nil)
}

func checkStream(path string) error {
	if tarstream.Format(path) != "" {
		return tarstream.Visit(path, func(*tar.Header, io.Reader) error { return nil })
	}
	_, err := singleMember(path)
	return err
}
