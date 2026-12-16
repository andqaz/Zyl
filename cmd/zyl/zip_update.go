// Создаёт проверенную копию ZIP по снимку и явному списку изменений.
// CLI публикует только новое имя. В WinUI заменой исходника управляет
// владелец блокировки после успешного завершения этого процесса.
package main

import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"maps"
	"os"
	"path/filepath"
	"strings"

	"zyl/internal/publish"
	"zyl/internal/volumes"
)

func updateZIP(args []string) error {
	if len(args) != 5 {
		return fmt.Errorf("zyl update-zip ZIP КАТАЛОГ ПЛАН ВЫБОР НОВЫЙ_ZIP")
	}
	src, dir, dest := args[0], args[1], args[4]
	var selection zipSelection
	data, err := os.ReadFile(args[3])
	if err != nil {
		return err
	}
	if err = json.Unmarshal(data, &selection); err != nil {
		return err
	}
	actions, err := selection.actions()
	if err != nil {
		return err
	}
	plan, err := loadZIPPlan(args[2], actions)
	if err != nil {
		return err
	}
	if _, err = os.Lstat(dest); !os.IsNotExist(err) {
		if err != nil {
			return err
		}
		return os.ErrExist
	}
	if !strings.EqualFold(filepath.Ext(src), ".zip") {
		return zip.ErrFormat
	}
	parts, err := volumes.OpenWinZIP(src)
	if err != nil {
		return err
	}
	if parts != nil {
		parts.Close()
		return zip.ErrFormat
	}
	before, err := archiveIdentity(src)
	if err != nil {
		return err
	}
	if err = plan.checkArchive(src, before); err != nil {
		return err
	}
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	expected, err := hashZIP(src, nil, plan.Page, "", false)
	if err != nil {
		return err
	}
	if err = plan.validate(root, actions, expected); err != nil {
		return err
	}
	name, err := stageZIP(dest, func(out io.Writer) error {
		return writeZIPChanges(src, root, actions, plan.Page, out)
	})
	if err != nil {
		return err
	}
	defer os.Remove(name)
	got, err := hashZIP(name, nil, plan.Page, "", false)
	if err != nil {
		return err
	}
	if !maps.Equal(got, expected) {
		return fmt.Errorf("проверка SHA-256 нового ZIP не пройдена")
	}
	if err = plan.checkArchive(src, before); err != nil {
		return err
	}
	if err = plan.checkInputs(root, actions); err != nil {
		return err
	}
	return publish.Move(name, dest)
}

// Возвращает закрытый файл для проверки. При сбое записи или сброса
// удаляет только созданный здесь файл и сообщает также об ошибках очистки.
func stageZIP(dest string, write func(io.Writer) error) (string, error) {
	tmp, err := os.CreateTemp(filepath.Dir(dest), ".zyl-*.zip")
	if err != nil {
		return "", err
	}
	err = write(tmp)
	if err == nil {
		err = tmp.Sync()
	}
	if err = errors.Join(err, tmp.Close()); err != nil {
		return "", errors.Join(err, os.Remove(tmp.Name()))
	}
	return tmp.Name(), nil
}

func (p *zipUpdatePlan) checkArchive(src string, before os.FileInfo) error {
	digest, err := archiveDigest(src)
	if err != nil {
		return err
	}
	now, err := archiveIdentity(src)
	if err != nil {
		return err
	}
	if !os.SameFile(before, now) || !sameMetadata(before, now) || digest != p.Archive {
		return changedDuringScan(src)
	}
	return nil
}

func (p *zipUpdatePlan) validate(root *os.Root, actions map[string]zipAction, expected map[string][sha256.Size]byte) error {
	if err := p.checkInputs(root, actions); err != nil {
		return err
	}
	for name, action := range actions {
		_, exists := expected[name]
		if exists == (action == addZIP) {
			return changedDuringScan(name)
		}
		if action == deleteZIP {
			delete(expected, name)
			continue
		}
		expected[name] = p.Files[name]
	}
	// Не удаляем родителя, пока пользователь оставляет хотя бы одного потомка.
	for name := range expected {
		for parent := strings.TrimSuffix(name, "/"); ; {
			i := strings.LastIndexByte(parent, '/')
			if i < 0 {
				break
			}
			parent = parent[:i]
			if _, file := expected[parent]; file || actions[parent+"/"] == deleteZIP {
				return fmt.Errorf("конфликт родительского пути %q", parent)
			}
			expected[parent+"/"] = [sha256.Size]byte{}
		}
		if _, dir := expected[name+"/"]; dir {
			return fmt.Errorf("конфликт файла и папки %q", name)
		}
	}
	return nil
}

// Повторная проверка после сборки обнаруживает и изменения без смены размера или времени.
func (p *zipUpdatePlan) checkInputs(root *os.Root, actions map[string]zipAction) error {
	buf := make([]byte, 128<<10)
	for name, action := range actions {
		path := strings.TrimSuffix(name, "/")
		info, err := root.Lstat(path)
		if action == deleteZIP {
			if !os.IsNotExist(err) {
				return changedDuringScan(name)
			}
			continue
		}
		if err != nil {
			return err
		}
		if strings.HasSuffix(name, "/") && info.IsDir() {
			continue
		}
		if !info.Mode().IsRegular() || strings.HasSuffix(name, "/") {
			return changedDuringScan(name)
		}
		f, err := root.Open(path)
		if err != nil {
			return err
		}
		h := sha256.New()
		_, err = io.CopyBuffer(h, struct{ io.Reader }{f}, buf)
		if err = errors.Join(err, f.Close()); err != nil {
			return err
		}
		sum := p.Files[name]
		if !bytes.Equal(h.Sum(nil), sum[:]) {
			return changedDuringScan(name)
		}
	}
	return nil
}
