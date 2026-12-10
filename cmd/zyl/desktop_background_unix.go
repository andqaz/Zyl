//go:build linux || darwin

// Фоновая проверка стабильного выпуска для GTK и AppKit. Метка времени и
// блокировки общие для окон одного пользователя, включая быстрые операции.
package main

import (
	"errors"
	"fmt"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"syscall"
	"time"
)

// backgroundUpdate загружает проверенный пакет и дожидается закрытия окон.
// Ошибка сети или установки сохраняется для страницы настроек.
func backgroundUpdate(dir, target string) (err error) {
	lock, err := os.OpenFile(filepath.Join(dir, "worker"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer lock.Close()
	if err = syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); errors.Is(err, syscall.EWOULDBLOCK) {
		return nil
	} else if err != nil {
		return err
	}
	stamp := filepath.Join(dir, "last-check")
	if info, e := os.Stat(stamp); e == nil && time.Since(info.ModTime()) < 24*time.Hour {
		return nil
	}
	if err = os.WriteFile(stamp, []byte(unixVersion), 0600); err != nil {
		return err
	}
	state := func(value string) {
		tmp := filepath.Join(dir, "status.tmp")
		if os.WriteFile(tmp, []byte(value), 0600) == nil {
			_ = os.Rename(tmp, filepath.Join(dir, "status"))
		}
	}
	defer func() {
		if err != nil {
			state("failed")
		}
	}()
	state("checking")
	client := &http.Client{Timeout: 3 * time.Minute}
	release, asset, err := latestAsset(client)
	if err != nil {
		return err
	}
	if asset.Name == "" {
		state("current")
		return nil
	}
	state("downloading")
	stage, err := os.MkdirTemp(dir, "package-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	pkg := filepath.Join(stage, asset.Name)
	if err = downloadAsset(client, asset, pkg); err != nil {
		return err
	}
	state("ready")
	activity, err := os.OpenFile(filepath.Join(dir, "activity"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer activity.Close()
	for {
		if _, e := os.Stat(filepath.Join(dir, "disabled")); e == nil {
			state("ready")
			return nil
		}
		err = syscall.Flock(int(activity.Fd()), syscall.LOCK_EX|syscall.LOCK_NB)
		if err == nil {
			break
		}
		if !errors.Is(err, syscall.EWOULDBLOCK) {
			return err
		}
		time.Sleep(time.Second)
	}
	if runtime.GOOS == "darwin" {
		err = installMacUpdate([]string{pkg, target, release.Tag, asset.Digest})
	} else {
		output, e := exec.Command("/usr/bin/pkexec", "/usr/bin/apt-get", "-y", "install", pkg).CombinedOutput()
		if e != nil {
			err = fmt.Errorf("install: %w: %s", e, output)
		}
	}
	if err == nil {
		state("activated")
	}
	return err
}
