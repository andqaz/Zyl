// Контроль изменений дерева на протяжении сверки архива.
// Работает в порядке fs.WalkDir, не сохраняет вторую карту имён и не читает содержимое повторно.
package main

import (
	"bufio"
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"hash"
	"io/fs"
)

type treeStamp struct {
	digest hash.Hash
	writer *bufio.Writer
}

func newTreeStamp() *treeStamp {
	h := sha256.New()
	return &treeStamp{h, bufio.NewWriter(h)}
}

// Имя отделено нулём, который не может встретиться в пути. Даты каталогов
// не участвуют в сверке: для них важны только имена и тип.
func (s *treeStamp) add(name string, d fs.DirEntry) error {
	var record [18]byte
	if d.IsDir() {
		record[1] = 1
	} else {
		info, err := d.Info()
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() {
			return changedDuringScan(name)
		}
		binary.LittleEndian.PutUint64(record[2:], uint64(info.Size()))
		binary.LittleEndian.PutUint64(record[10:], uint64(info.ModTime().UnixNano()))
	}
	if _, err := s.writer.WriteString(name); err != nil {
		return err
	}
	_, err := s.writer.Write(record[:])
	return err
}

// Второй обход использует сведения каталога Windows, без открытия каждого файла.
func (s *treeStamp) verify(tree fs.FS, skip map[string]bool) error {
	next := newTreeStamp()
	err := fs.WalkDir(tree, ".", func(name string, d fs.DirEntry, err error) error {
		if err != nil || name == "." || skip[name] {
			return err
		}
		return next.add(name, d)
	})
	if err != nil {
		return err
	}
	if err = s.writer.Flush(); err != nil {
		return err
	}
	if err = next.writer.Flush(); err != nil {
		return err
	}
	if !bytes.Equal(s.digest.Sum(nil), next.digest.Sum(nil)) {
		return fmt.Errorf("содержимое папки изменилось во время сверки, повторите проверку")
	}
	return nil
}
