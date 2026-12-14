// Проверяет путь из окна упаковки macOS: создание с прогрессом, штатную
// проверку UDIF и чтение исходных данных после подключения тома.
package diskimage

import (
	"os"
	"os/exec"
	"path/filepath"
	"testing"
)

func TestMacDMGProgressAndMount(t *testing.T) {
	dir := t.TempDir()
	src := filepath.Join(dir, "Қазақша.txt;1")
	const content = "Проверка DMG\n"
	if err := os.WriteFile(src, []byte(content), 0600); err != nil {
		t.Fatal(err)
	}
	target := filepath.Join(dir, "sample.dmg")
	var last int
	err := Create(src, target, 0, func(n int) {
		if n < last || n > 100 {
			t.Errorf("progress %d after %d", n, last)
		}
		last = n
	})
	if err != nil || last == 0 {
		t.Fatalf("create: progress=%d, error=%v", last, err)
	}
	if log, err := exec.Command("/usr/bin/hdiutil", "verify", target).CombinedOutput(); err != nil {
		t.Fatalf("verify: %v: %s", err, log)
	}
	mount := filepath.Join(dir, "mount")
	if err := os.Mkdir(mount, 0700); err != nil {
		t.Fatal(err)
	}
	if log, err := exec.Command("/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mount, target).CombinedOutput(); err != nil {
		t.Fatalf("attach: %v: %s", err, log)
	}
	t.Cleanup(func() {
		if log, err := exec.Command("/usr/bin/hdiutil", "detach", mount).CombinedOutput(); err != nil {
			t.Errorf("detach: %v: %s", err, log)
		}
	})
	data, err := os.ReadFile(filepath.Join(mount, filepath.Base(src)))
	if err != nil || string(data) != content {
		t.Fatalf("mounted payload %q: %v", data, err)
	}
}
