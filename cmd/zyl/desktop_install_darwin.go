//go:build darwin

// Заменяет установленный комплект атомарным обменом на одном томе. Перед
// обменом проверяет хеш выпуска, подпись комплекта, идентификатор и версию.
package main

import (
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"golang.org/x/sys/unix"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

func installMacUpdate(args []string) error {
	if len(args) != 4 {
		return fmt.Errorf("invalid update arguments")
	}
	pkg, bundle, tag, digest := args[0], args[1], args[2], args[3]
	if !newerRelease(tag) || filepath.Ext(bundle) != ".app" {
		return fmt.Errorf("invalid update target")
	}
	check := func(dir, key string) (string, error) {
		b, err := exec.Command("/usr/libexec/PlistBuddy", "-c", "Print :"+key, filepath.Join(dir, "Contents/Info.plist")).Output()
		return strings.TrimSpace(string(b)), err
	}
	id, err := check(bundle, "CFBundleIdentifier")
	if err != nil || id != "io.github.andqaz.Zyl" {
		return fmt.Errorf("invalid installed bundle")
	}
	installed, err := check(bundle, "CFBundleShortVersionString")
	if err != nil || installed != unixVersion {
		return fmt.Errorf("installed version changed before activation")
	}
	f, err := os.Open(pkg)
	if err != nil {
		return err
	}
	h := sha256.New()
	_, err = io.Copy(h, f)
	f.Close()
	if err != nil {
		return err
	}
	if "sha256:"+hex.EncodeToString(h.Sum(nil)) != digest {
		return fmt.Errorf("package digest mismatch")
	}
	stage, err := os.MkdirTemp(filepath.Dir(bundle), ".zyl-update-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	if err = copyMacDiskImage(pkg, stage); err != nil {
		return err
	}
	fresh := filepath.Join(stage, "Zyl.app")
	id, err = check(fresh, "CFBundleIdentifier")
	if err != nil || id != "io.github.andqaz.Zyl" {
		return fmt.Errorf("invalid new bundle")
	}
	version, err := check(fresh, "CFBundleShortVersionString")
	if err != nil || "v"+version != tag {
		return fmt.Errorf("version mismatch")
	}
	if err = exec.Command("/usr/bin/codesign", "--verify", "--deep", "--strict", fresh).Run(); err != nil {
		return err
	}
	return unix.RenameatxNp(unix.AT_FDCWD, fresh, unix.AT_FDCWD, bundle, unix.RENAME_SWAP)
}

// Монтирует проверенный образ только для чтения и копирует приложение на том
// назначения. Каталог монтирования удаляется только после отключения образа.
func copyMacDiskImage(image, stage string) error {
	mount, err := os.MkdirTemp("", "zyl-volume-")
	if err != nil {
		return err
	}
	defer os.Remove(mount)
	if out, err := exec.Command("/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mount, image).CombinedOutput(); err != nil {
		return fmt.Errorf("mount update: %w: %s", err, out)
	}
	copyErr := exec.Command("/usr/bin/ditto", filepath.Join(mount, "Zyl.app"), filepath.Join(stage, "Zyl.app")).Run()
	if out, err := exec.Command("/usr/bin/hdiutil", "detach", mount).CombinedOutput(); err != nil {
		return fmt.Errorf("detach update: %w: %s", err, out)
	}
	return copyErr
}
