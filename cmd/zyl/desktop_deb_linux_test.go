//go:build linux

// Проверяет активацию собранного DEB в изолированном профиле пользователя.
// Тест запускается в CI с путём к артефакту и версией предыдущего клиента.
package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestActivatePackagedDeb(t *testing.T) {
	pkg := os.Getenv("ZYL_TEST_DEB")
	if pkg == "" {
		t.Skip("requires built DEB")
	}
	currentVersion := unixVersion
	unixVersion = "1.2.5"
	t.Cleanup(func() { unixVersion = currentVersion })
	root := t.TempDir()
	t.Setenv("XDG_DATA_HOME", root)
	base := filepath.Join(root, "zyl", "versions")
	old := filepath.Join(base, unixVersion)
	if err := os.MkdirAll(old, 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(unixVersion, filepath.Join(base, "current")); err != nil {
		t.Fatal(err)
	}
	if err := activateDeb(pkg, "v1.2.8"); err != nil {
		t.Fatal(err)
	}
	cli := filepath.Join(base, "current", "zyl")
	out, err := exec.Command(cli, "--version").Output()
	if err != nil || strings.TrimSpace(string(out)) != "Zyl 1.2.8" {
		t.Fatalf("%s: %v", out, err)
	}
	if _, err := os.Stat(old); !os.IsNotExist(err) {
		t.Fatal("old version still present", err)
	}
}
