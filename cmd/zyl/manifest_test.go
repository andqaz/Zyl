// Проверяет обработку внешних списков SHA-256 и точное совпадение дерева
// обычных файлов после распаковки без зависимости от архивного декодера.
package main

import (
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// TestManifestInput проверяет отказы при неоднозначных или неполных данных.
func TestManifestInput(t *testing.T) {
	sum := fmt.Sprintf("%x", sha256.Sum256(nil))
	for _, raw := range []string{
		"null", "[]", "{", "{}{}", `{"a":"abc"}`,
		`{"a":"` + sum + `","a":"` + sum + `"}`,
		`{"../a":"` + sum + `"}`, `{"C:/a":"` + sum + `"}`,
		`{"a":"` + strings.Repeat("x", 64) + `"}`,
	} {
		if _, err := readManifest(strings.NewReader(raw)); err == nil {
			t.Errorf("принят неверный список %s", raw)
		}
	}
}

// TestManifestWorkerFailure проверяет остановку обхода при ошибке работника
// с заполненной очередью и повторную проверку после исправления файла.
func TestManifestWorkerFailure(t *testing.T) {
	root := t.TempDir()
	list := filepath.Join(t.TempDir(), "files.json")
	files := make(map[string]string)
	for i := range 100 {
		name := fmt.Sprintf("%03d.txt", i)
		files[name] = fmt.Sprintf("%x", sha256.Sum256([]byte(name)))
		if err := os.WriteFile(filepath.Join(root, name), []byte(name), 0600); err != nil {
			t.Fatal(err)
		}
	}
	raw, err := json.Marshal(files)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(list, raw, 0600); err != nil {
		t.Fatal(err)
	}
	for _, content := range []string{"broken", "000.txt"} {
		if err := os.WriteFile(filepath.Join(root, "000.txt"), []byte(content), 0600); err != nil {
			t.Fatal(err)
		}
		n, err := verifyManifest(list, root)
		if content == "broken" {
			if err == nil || !strings.Contains(err.Error(), "000.txt") {
				t.Fatalf("потеряна ошибка работника: %v", err)
			}
		} else if err != nil || n != len(files) {
			t.Fatalf("проверено %d записей, ошибка %v", n, err)
		}
	}
}

// TestVerifyManifest проверяет пропуски, лишние файлы и изменение содержимого.
func TestVerifyManifest(t *testing.T) {
	root := t.TempDir()
	list := filepath.Join(t.TempDir(), "list.json")
	if err := os.Mkdir(filepath.Join(root, "папка"), 0700); err != nil {
		t.Fatal(err)
	}
	write := func(path, content string) {
		t.Helper()
		if err := os.WriteFile(path, []byte(content), 0600); err != nil {
			t.Fatal(err)
		}
	}
	check := func(ok bool) {
		t.Helper()
		n, err := verifyManifest(list, root)
		if (err == nil) != ok || (ok && n != 1) {
			t.Fatalf("найдено %d, ошибка %v", n, err)
		}
	}
	write(list, fmt.Sprintf(`{"папка/file":"%X"}`, sha256.Sum256([]byte("abc"))))
	file := filepath.Join(root, "папка", "file")
	check(false)
	write(file, "xyz")
	check(false)
	write(file, "abc")
	check(true)
	write(filepath.Join(root, "extra"), "")
	check(false)
}

// TestManifestReport проверяет полный отчёт и совместимость с прежней сверкой.
func TestManifestReport(t *testing.T) {
	dir := t.TempDir()
	write := func(name, value string) {
		t.Helper()
		if err := os.WriteFile(filepath.Join(dir, name), []byte(value), 0600); err != nil {
			t.Fatal(err)
		}
	}
	var out strings.Builder
	run := func(path string) {
		t.Helper()
		out.Reset()
		if err := manifestReport(&out, dir, path); err != nil {
			t.Fatal(err)
		}
	}
	run("")
	if out.String() != "{}\n" {
		t.Fatal(out.String())
	}
	write("қазақ", "A")
	write("b", "B")
	write("c", "C")
	run("")
	external := filepath.Join(t.TempDir(), "sum.json")
	if err := os.WriteFile(external, []byte(out.String()), 0600); err != nil {
		t.Fatal(err)
	}
	if n, err := verifyManifest(external, dir); err != nil || n != 3 {
		t.Fatal(n, err)
	}
	write("list.json", out.String())
	list := filepath.Join(dir, "list.json")
	run(list)
	if out.String() != `{"Matched":3,"Changed":[],"Missing":[],"Extra":[]}`+"\n" {
		t.Fatal(out.String())
	}
	write("қазақ", "changed")
	if err := os.Remove(filepath.Join(dir, "c")); err != nil {
		t.Fatal(err)
	}
	write("new", "")
	run(list)
	if out.String() != `{"Matched":1,"Changed":["қазақ"],"Missing":["c"],"Extra":["new"]}`+"\n" {
		t.Fatal(out.String())
	}
	write("list.json", `{"../outside":"`+strings.Repeat("0", 64)+`"}`)
	if err := manifestReport(&out, dir, list); err == nil {
		t.Fatal("принят внешний путь")
	}
}
