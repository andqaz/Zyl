// Проверяет выборочное обновление ZIP на временных файлах.
// В том числе проверяется отказ до публикации при устаревшем плане и сбое записи.
package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"testing"
)

func updateFixture(t *testing.T) []string {
	t.Helper()
	src := testComparisonZIP(t, "same", "keep", "change", "gone", "dir/file", "empty/")
	d := t.TempDir()
	args := []string{src, filepath.Join(d, "data"), filepath.Join(d, "plan"), filepath.Join(d, "selection"), filepath.Join(d, "result.zip")}
	if err := os.MkdirAll(filepath.Join(args[1], "new"), 0700); err != nil {
		t.Fatal(err)
	}
	for n, data := range map[string]string{"same": "original", "keep": "ignored", "change": "modified", "new/Я.txt": "added", "skip": "ignore"} {
		if err := os.WriteFile(filepath.Join(args[1], n), []byte(data), 0600); err != nil {
			t.Fatal(err)
		}
	}
	if err := compareArchive(io.Discard, []string{"-plan", args[2], src, args[1]}); err != nil {
		t.Fatal(err)
	}
	writeChoice(t, args, zipSelection{[]string{"new/Я.txt"}, []string{"change"}, []string{"gone", "dir/file"}})
	return args
}

func writeChoice(t *testing.T, args []string, selection zipSelection) {
	t.Helper()
	b, err := json.Marshal(selection)
	if err != nil {
		t.Fatal(err)
	}
	if err = os.WriteFile(args[3], b, 0600); err != nil {
		t.Fatal(err)
	}
}

// TestZIPSelection проверяет точный состав, пустые папки и неизменность оригинала.
func TestZIPSelection(t *testing.T) {
	a := updateFixture(t)
	before, err := os.ReadFile(a[0])
	if err != nil {
		t.Fatal(err)
	}
	if err = updateZIP(a); err != nil {
		t.Fatal(err)
	}
	after, err := os.ReadFile(a[0])
	if err != nil || !bytes.Equal(before, after) {
		t.Fatal("исходник изменён")
	}
	z, err := zip.OpenReader(a[4])
	if err != nil {
		t.Fatal(err)
	}
	defer z.Close()
	want := map[string]string{"same": "original", "keep": "original", "change": "modified", "new/Я.txt": "added", "dir/": "", "empty/": ""}
	for _, f := range z.File {
		input, err := f.Open()
		if err != nil {
			t.Fatal(err)
		}
		data, err := io.ReadAll(input)
		input.Close()
		if v, ok := want[f.Name]; err != nil || !ok || v != string(data) {
			t.Fatalf("%s: %s %v", f.Name, data, err)
		}
		delete(want, f.Name)
	}
	if len(want) != 0 {
		t.Fatal(want)
	}
	if err = updateZIP(a); !errors.Is(err, os.ErrExist) {
		t.Fatal(err)
	}
}

// TestZIPRefusal проверяет отмену публикации при конфликте выбора или изменении файлов.
func TestZIPRefusal(t *testing.T) {
	for _, reason := range []string{"archive", "same-size", "returned", "duplicate", "parent", "wrong-group", "escape", "empty"} {
		t.Run(reason, func(t *testing.T) {
			a := updateFixture(t)
			switch reason {
			case "archive", "same-size", "returned":
				target := map[string]string{"archive": a[0], "same-size": filepath.Join(a[1], "change"), "returned": filepath.Join(a[1], "gone")}[reason]
				info, _ := os.Stat(target)
				if err := os.WriteFile(target, []byte("replaced"), 0600); err != nil {
					t.Fatal(err)
				}
				if info != nil {
					if err := os.Chtimes(target, info.ModTime(), info.ModTime()); err != nil {
						t.Fatal(err)
					}
				}
			case "duplicate":
				writeChoice(t, a, zipSelection{Delete: []string{"gone", "gone"}})
			case "parent":
				writeChoice(t, a, zipSelection{Delete: []string{"dir/"}})
			case "wrong-group":
				writeChoice(t, a, zipSelection{Delete: []string{"keep"}})
			case "escape":
				writeChoice(t, a, zipSelection{Add: []string{"../skip"}})
			case "empty":
				writeChoice(t, a, zipSelection{})
			}
			if err := updateZIP(a); err == nil {
				t.Fatal("обновление не отклонено")
			}
			if _, err := os.Stat(a[4]); !os.IsNotExist(err) {
				t.Fatal("результат опубликован")
			}
		})
	}
}

type shortDisk struct{}

func (shortDisk) Write(p []byte) (int, error) { return 0, io.ErrShortWrite }

// TestZIPWriteFailure имитирует нехватку места при сбросе буфера ZIP.
func TestZIPWriteFailure(t *testing.T) {
	a := updateFixture(t)
	root, err := os.OpenRoot(a[1])
	if err != nil {
		t.Fatal(err)
	}
	defer root.Close()
	if err = writeZIPChanges(a[0], root, map[string]zipAction{"change": replaceZIP}, 0, shortDisk{}); !errors.Is(err, io.ErrShortWrite) {
		t.Fatal(err)
	}
}

// TestZIPPlanIntegrity проверяет, что неполный план или порча даже невыбранной записи блокирует публикацию.
func TestZIPPlanIntegrity(t *testing.T) {
	a := updateFixture(t)
	raw, err := os.ReadFile(a[2])
	if err != nil {
		t.Fatal(err)
	}
	at := bytes.Index(raw, []byte("skip"))
	if at < 0 {
		t.Fatal("нет записи skip")
	}
	damaged := bytes.Clone(raw)
	damaged[at] ^= 1
	for _, data := range [][]byte{raw[:len(raw)-1], damaged, append(bytes.Clone(raw), 0)} {
		if err := os.WriteFile(a[2], data, 0600); err != nil {
			t.Fatal(err)
		}
		if err := updateZIP(a); err == nil {
			t.Fatal("принят повреждённый план")
		}
		if _, err := os.Stat(a[4]); !os.IsNotExist(err) {
			t.Fatal("опубликован результат")
		}
	}
}

// TestZIPPlanFilter проверяет, что загрузка не удерживает другие имена и разрешает только исходное действие.
func TestZIPPlanFilter(t *testing.T) {
	a := updateFixture(t)
	plan, err := loadZIPPlan(a[2], map[string]zipAction{"change": replaceZIP})
	if err != nil {
		t.Fatal(err)
	}
	if len(plan.Files) != 1 {
		t.Fatal(len(plan.Files))
	}
	if _, err = loadZIPPlan(a[2], map[string]zipAction{"change": addZIP}); err == nil {
		t.Fatal("неверное действие")
	}
	if _, err = loadZIPPlan(a[2], map[string]zipAction{"bad": deleteZIP}); err == nil {
		t.Fatal("имя отсутствует")
	}
}
