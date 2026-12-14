// Проверяет пакетный подсчёт Windows на границах нескольких порций
// и сохранение имён каталогов с символами за пределами BMP.
package sourcebytes

import (
	"os"
	"path/filepath"
	"strconv"
	"testing"
)

func TestWindowsDirectoryBatches(t *testing.T) {
	root := t.TempDir()
	dir := filepath.Join(root, "Құжаттар-🗂")
	if err := os.Mkdir(dir, 0700); err != nil {
		t.Fatal(err)
	}
	for i := range 1000 {
		if err := os.WriteFile(filepath.Join(root, "sample-"+strconv.Itoa(i)), []byte("x"), 0600); err != nil {
			t.Fatal(err)
		}
	}
	n, dirs, err := scanDir(root)
	if err != nil || n != 1000 || len(dirs) != 1 || dirs[0] != dir {
		t.Fatalf("scan = %d, %v, %v", n, dirs, err)
	}
}
