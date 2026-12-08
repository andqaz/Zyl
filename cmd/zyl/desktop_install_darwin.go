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
	if err = exec.Command("/usr/bin/ditto", "-x", "-k", pkg, stage).Run(); err != nil {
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
