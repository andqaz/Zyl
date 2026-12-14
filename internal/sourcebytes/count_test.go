// Проверяет точность общего счётчика ZIP и TAR на дереве с пустыми
// каталогами, одиночными файлами и ссылками за пределы дерева.
package sourcebytes

import (
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"testing"
)

func TestCountTree(t *testing.T) {
	root := t.TempDir()
	for i, name := range []string{"one", "two", "three", "four", "five"} {
		dir := filepath.Join(root, name, "empty")
		if err := os.MkdirAll(dir, 0700); err != nil {
			t.Fatal(err)
		}
		file := filepath.Join(root, name, "item")
		if err := os.WriteFile(file, make([]byte, i), 0600); err != nil {
			t.Fatal(err)
		}
		if n, err := Count(file); err != nil || n != int64(i) {
			t.Fatalf("Count(file) = %d, %v", n, err)
		}
	}
	if n, err := Count(root); err != nil || n != 10 {
		t.Fatalf("Count(tree) = %d, %v", n, err)
	}
	if _, err := Count(filepath.Join(root, "missing")); !os.IsNotExist(err) {
		t.Fatalf("missing file: %v", err)
	}
}

func TestCountSkipsDirectoryLink(t *testing.T) {
	root, outside := t.TempDir(), t.TempDir()
	if err := os.WriteFile(filepath.Join(outside, "item"), []byte("outside"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(root, "link")); err != nil {
		t.Skipf("symlink unavailable: %v", err)
	}
	if n, err := Count(root); err != nil || n != 0 {
		t.Fatalf("Count(tree with link) = %d, %v", n, err)
	}
}

// Дерево сначала узкое, затем очередь разрастается и снова сокращается.
// При любом доступном числе процессоров каждый файл учитывается ровно один раз.
func TestCountBranches(t *testing.T) {
	root := t.TempDir()
	var expected int64
	for i := range 32 {
		for j := range 4 {
			dir := filepath.Join(root, "chain", "next", strconv.Itoa(i), strconv.Itoa(j))
			if err := os.MkdirAll(dir, 0700); err != nil {
				t.Fatal(err)
			}
			size := i + j
			if err := os.WriteFile(filepath.Join(dir, "item"), make([]byte, size), 0600); err != nil {
				t.Fatal(err)
			}
			expected += int64(size)
		}
	}
	previous := runtime.GOMAXPROCS(1)
	defer runtime.GOMAXPROCS(previous)
	for _, limit := range []int{1, 2, 8, 24} {
		runtime.GOMAXPROCS(limit)
		if n, err := Count(root); err != nil || n != expected {
			t.Fatalf("limit %d: got %d, %v; want %d", limit, n, err, expected)
		}
	}
}

// Ошибка в одной ветке не должна оставлять работников заблокированными на отправке.
func TestCountBranchesError(t *testing.T) {
	root := t.TempDir()
	_, err := countBranches([]string{root, filepath.Join(root, "missing"), root}, 0)
	if !os.IsNotExist(err) {
		t.Fatalf("missing directory: %v", err)
	}
}
