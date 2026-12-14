//go:build linux || darwin

// Устанавливает содержимое проверенного DEB в профиль пользователя.
// Символическая ссылка current переключается атомарно после проверки CLI.
package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

// activateDeb запускается только при исключительной блокировке активности.
func activateDeb(pkg, tag string) error {
	root := os.Getenv("XDG_DATA_HOME")
	if !filepath.IsAbs(root) {
		home, err := os.UserHomeDir()
		if err != nil {
			return err
		}
		root = filepath.Join(home, ".local", "share")
	}
	base := filepath.Join(root, "zyl", "versions")
	if err := os.MkdirAll(base, 0700); err != nil {
		return err
	}
	stage, err := os.MkdirTemp(base, ".unpack-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	if out, err := exec.Command("/usr/bin/dpkg-deb", "-x", pkg, stage).CombinedOutput(); err != nil {
		return fmt.Errorf("dpkg-deb: %w: %s", err, out)
	}
	fresh := filepath.Join(stage, "usr", "lib", "zyl")
	version := strings.TrimPrefix(tag, "v")
	if !newerRelease(tag) {
		return fmt.Errorf("invalid release tag %q", tag)
	}
	out, err := exec.Command(filepath.Join(fresh, "zyl"), "--version").Output()
	if err != nil || strings.TrimSpace(string(out)) != "Zyl "+version {
		return fmt.Errorf("unexpected CLI version in DEB")
	}
	if st, err := os.Stat(filepath.Join(fresh, "Zyl")); err != nil || !st.Mode().IsRegular() || st.Mode()&0111 == 0 {
		return fmt.Errorf("missing GTK executable")
	}
	current := filepath.Join(base, "current")
	previous, _ := os.Readlink(current)
	if previous == version {
		return nil
	}
	dst := filepath.Join(base, version)
	// После прерванной установки могла остаться ещё не активированная копия.
	if err = os.RemoveAll(dst); err != nil {
		return err
	}
	if err = os.Rename(fresh, dst); err != nil {
		return err
	}
	link := filepath.Join(stage, "active")
	if err = os.Symlink(version, link); err != nil {
		return err
	}
	if err = os.Rename(link, current); err != nil {
		return err
	}
	if previous != "" && strings.Trim(previous, "0123456789.") == "" && previous != "." && previous != ".." {
		return os.RemoveAll(filepath.Join(base, previous))
	}
	return nil
}
