// Проверяет распаковку старых RAR и непрерывного потока RAR5 без внешних утилит.
package unpack

import (
	"bytes"
	"encoding/base64"
	"os"
	"path/filepath"
	"slices"
	"sync"
	"testing"

	rar "github.com/nwaples/rardecode/v2"
)

// TestRARSolidProgress проверяет сохранение словаря между файлами и итоговый прогресс.
func TestRARSolidProgress(t *testing.T) {
	// RAR 7.23, ключи -m3 -s -qo- -ts-.
	const fixture = "UmFyIRoHAQDYGzJRAwEEBErD6WsXAgL1gAAEsNsGIH0QWGeAGwAFYS50eHTC6nIjUAUk+DO/sK/l3V/OeBQRoVEH" +
		"ffZHJZM8mJzAfvu+M8/tdvP/WM8aY0z3n4/21B/tsz/bZn+2zP9tmf7bM/22Z/tsz/bZn+2zP9tmf7bM/22Z/tsz" +
		"/bZn+2zP9tmf7bM/22Z/tsz/bZn+2zP9tmf7asC+Tt/MFwICvIAABNSDBCCMUl1jwBsABWIudHh0xaY5MwL8IqsP" +
		"Fhf5L9uz2gvdL3S90vdL3S90vdL3S90vdL3S90vdL3S90vdL3S90vdL3S90vdL3Sl2zcHXdWUQMFBAA="
	data, err := base64.StdEncoding.DecodeString(fixture)
	if err != nil {
		t.Fatal(err)
	}
	path := filepath.Join(t.TempDir(), "solid.rar")
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	line := []byte("Zyl archives and data\n")
	a, b := bytes.Repeat(line, 5000), append(bytes.Repeat(line, 3000), "last"...)
	var names []string
	var sizes []int64
	err = VisitRAR(path, func(h *rar.FileHeader) {
		names = append(names, h.Name)
		sizes = append(sizes, h.UnPackedSize)
	})
	if err != nil || !slices.Equal(names, []string{"a.txt", "b.txt"}) ||
		!slices.Equal(sizes, []int64{int64(len(a)), int64(len(b))}) {
		t.Fatalf("каталог %v, размеры %v, ошибка %v", names, sizes, err)
	}
	if total, largest, err := rarSizes(path); err != nil || largest != uint64(len(a)) || total != uint64(len(a)+len(b)) {
		t.Fatalf("размер %d, ошибка %v", total, err)
	}
	for _, workers := range []int{1, 8} {
		dest := t.TempDir()
		last := 0
		err := ExtractProgress(path, dest, workers, func(value int) {
			if value < last || value > 100 {
				t.Errorf("прогресс %d → %d", last, value)
			}
			last = value
		})
		if err != nil || last != 100 {
			t.Fatalf("прогресс %d, ошибка %v", last, err)
		}
		for name, want := range map[string][]byte{"a.txt": a, "b.txt": b} {
			got, err := os.ReadFile(filepath.Join(dest, name))
			if err != nil || !bytes.Equal(got, want) {
				t.Fatalf("%s: получено %d байт, ошибка %v", name, len(got), err)
			}
		}
	}
}

func TestRARStoredMemberChecksum(t *testing.T) {
	archive, err := base64.StdEncoding.DecodeString("UmFyIRoHAM+QcwAADQAAAAAAAABZM3QAgC8AFgAAABYAAAACwVA2MQAAIVAUMA8AIAAAAGZvbGRlci9kZW1vLnR4dFp5bCBSQVIgY29tcGF0aWJpbGl0eQoEsHsAAAcA")
	if err != nil {
		t.Fatal(err)
	}
	want := []byte("Zyl RAR compatibility\n")
	p := filepath.Join(t.TempDir(), "legacy.RAR")
	for _, damaged := range []bool{false, true} {
		if damaged {
			archive[bytes.Index(archive, want)] ^= 1
		}
		if err := os.WriteFile(p, archive, 0600); err != nil {
			t.Fatal(err)
		}
		dest := t.TempDir()
		err := Extract(p, dest, 2)
		if damaged {
			if err == nil {
				t.Fatal("не обнаружена ошибка CRC")
			}
			continue
		}
		if err != nil {
			t.Fatal(err)
		}
		got, err := os.ReadFile(filepath.Join(dest, "folder", "demo.txt"))
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("результат %q, ошибка %v", got, err)
		}
	}
}

// TestRARSharedDirectory проверяет конкурирующее создание одного каталога,
// повторный открытый дескриптор и изоляцию от пути вне корня.
func TestRARSharedDirectory(t *testing.T) {
	root, err := os.OpenRoot(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	defer root.Close()
	var cache rarDirectories
	defer cache.close()
	const workers = 8
	var dirs [workers]*os.Root
	var group sync.WaitGroup
	for i := range workers {
		group.Go(func() {
			dir, borrowed, err := cache.open(root, "parent/child")
			if err != nil || !borrowed {
				t.Errorf("open: %v, shared=%v", err, borrowed)
				return
			}
			dirs[i] = dir
		})
	}
	group.Wait()
	if _, _, err := cache.open(root, "../outside"); err == nil {
		t.Fatal("выход из корня")
	}
	for _, dir := range dirs {
		if dir == nil || dir != dirs[0] {
			t.Fatal("нет общего каталога")
		}
	}
	d := workerDirectory{dir: dirs[0], borrowed: true}
	d.close()
	if _, err := dirs[0].Stat("."); err != nil {
		t.Fatal(err)
	}
}
