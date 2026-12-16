//go:build linux || darwin

// Фоновая проверка стабильного выпуска для GTK и AppKit. Метка времени и
// блокировки общие для окон одного пользователя, включая быстрые операции.
package main

import (
	"errors"
	"net/http"
	"os"
	"path/filepath"
	"runtime"
	"syscall"
	"time"
)

// backgroundUpdate загружает проверенный пакет и дожидается закрытия окон.
// Ошибка сети или установки сохраняется для страницы настроек.
func backgroundUpdate(dir, target string, manual bool) error {
	return checkAndStageUpdate(&http.Client{Timeout: 3 * time.Minute}, dir, target, installBackgroundPackage, manual)
}

func installBackgroundPackage(pkg, target, tag, digest string) error {
	if runtime.GOOS == "darwin" {
		return installMacUpdate([]string{pkg, target, tag, digest})
	}
	return activateDeb(pkg, tag)
}

func runBackgroundUpdate(client *http.Client, dir, target string, install func(string, string, string, string) error) error {
	return checkAndStageUpdate(client, dir, target, install, false)
}

// Ручная проверка пропускает только суточное ограничение. Блокировки
// загрузки и установки общие для всех способов запуска.
func checkAndStageUpdate(client *http.Client, dir, target string, install func(string, string, string, string) error, manual bool) (err error) {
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
	if info, e := os.Stat(stamp); !manual && e == nil && time.Since(info.ModTime()) < 24*time.Hour {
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
	work, err := os.OpenFile(filepath.Join(dir, "work"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer work.Close()
	if err = downloadAsset(client, asset, pkg, work); err != nil {
		return err
	}
	state("ready")
	activity, err := os.OpenFile(filepath.Join(dir, "activity"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer activity.Close()
	for {
		if _, e := os.Stat(filepath.Join(dir, "disabled")); !manual && e == nil {
			state("idle")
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
	err = install(pkg, target, release.Tag, asset.Digest)
	if err == nil {
		state("activated")
	}
	return err
}
