// Регрессии сверки архива и папки через CLI. Все записи и файлы изолированы в t.TempDir.
package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"reflect"
	"testing"
	"time"
)

// testComparisonZIP сохраняет записи в заданном порядке, включая дубликаты.
func testComparisonZIP(t *testing.T, names ...string) string {
	t.Helper()
	p := filepath.Join(t.TempDir(), "project.zip")
	var b bytes.Buffer
	w := zip.NewWriter(&b)
	for _, name := range names {
		f, err := w.CreateHeader(&zip.FileHeader{Name: name, Method: zip.Store})
		if err != nil {
			t.Fatal(err)
		}
		if name[len(name)-1] != '/' {
			if _, err = f.Write([]byte("original")); err != nil {
				t.Fatal(err)
			}
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, b.Bytes(), 0600); err != nil {
		t.Fatal(err)
	}
	return p
}

// TestArchiveCompare проверяет неявные и пустые каталоги, одинаковую длину при разном содержимом и неизменность данных.
func TestArchiveCompare(t *testing.T) {
	src := testComparisonZIP(t, "docs/текст.txt", "docs/", "empty/", "same", "missing", "gone/")
	dir := t.TempDir()
	for _, d := range []string{"docs", "empty", "new"} {
		if err := os.Mkdir(filepath.Join(dir, d), 0700); err != nil {
			t.Fatal(err)
		}
	}
	for n, s := range map[string]string{"docs/текст.txt": "modified", "same": "original", "extra": "other"} {
		if err := os.WriteFile(filepath.Join(dir, n), []byte(s), 0600); err != nil {
			t.Fatal(err)
		}
	}
	var out bytes.Buffer
	if err := compareArchive(&out, []string{src, dir}); err != nil {
		t.Fatal(err)
	}
	var got hashReport
	if err := json.Unmarshal(out.Bytes(), &got); err != nil {
		t.Fatal(err)
	}
	want := hashReport{3, []string{"docs/текст.txt"}, []string{"gone/", "missing"}, []string{"extra", "new/"}}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("%+v", got)
	}
	if data, err := os.ReadFile(filepath.Join(dir, "docs", "текст.txt")); err != nil || string(data) != "modified" {
		t.Fatal("файл изменился")
	}
}

// TestArchiveCompareRejects не допускает частичный отчёт при неоднозначных именах и ошибках CRC.
func TestArchiveCompareRejects(t *testing.T) {
	for _, names := range [][]string{{"../x"}, {"/x"}, {"a", "a"}, {"a/", "a/"}, {"a", "a/b"}, {"a/b", "a"}, {"bad-crc"}} {
		src := testComparisonZIP(t, names...)
		if names[0] == "bad-crc" {
			b, err := os.ReadFile(src)
			if err != nil {
				t.Fatal(err)
			}
			if err = os.WriteFile(src, bytes.Replace(b, []byte("original"), []byte("modified"), 1), 0600); err != nil {
				t.Fatal(err)
			}
		}
		var out bytes.Buffer
		if err := compareArchive(&out, []string{src, t.TempDir()}); err == nil || out.Len() != 0 {
			t.Errorf("не отклонено: %v", names)
		}
	}
}

// TestCompareArchiveReplaced моделирует замену архива между чтением и выдачей отчёта.
// Размер и время сохраняются, поэтому различить файлы можно только по идентификатору.
func TestCompareArchiveReplaced(t *testing.T) {
	src := testComparisonZIP(t, "item")
	info, err := archiveIdentity(src)
	if err != nil {
		t.Fatal(err)
	}
	old := src + ".old"
	if err := os.Rename(src, old); err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(old)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(src, data, 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.Chtimes(src, info.ModTime(), info.ModTime()); err != nil {
		t.Fatal(err)
	}
	var out bytes.Buffer
	if err := compareTree(&out, t.TempDir(), src, nil, map[string]os.FileInfo{src: info}); err == nil || out.Len() != 0 {
		t.Fatal("выдан отчёт для другого архива")
	}
}

// TestCompareFileChanged проверяет изменение файла после обхода папки до чтения работником.
func TestCompareFileChanged(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "item")
	if err := os.WriteFile(path, []byte("first"), 0600); err != nil {
		t.Fatal(err)
	}
	tree := os.DirFS(dir)
	stamp := newTreeStamp()
	entries, err := fs.ReadDir(tree, ".")
	if err != nil {
		t.Fatal(err)
	}
	if err = stamp.add("item", entries[0]); err != nil {
		t.Fatal(err)
	}
	if err = stamp.verify(tree, nil); err != nil {
		t.Fatal(err)
	}
	if err = os.Mkdir(filepath.Join(dir, "extra"), 0700); err != nil {
		t.Fatal(err)
	}
	if err = stamp.verify(tree, nil); err == nil {
		t.Fatal("незамеченная папка")
	}
	if err = os.Remove(filepath.Join(dir, "extra")); err != nil {
		t.Fatal(err)
	}
	before, err := os.Stat(path)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte("other"), 0600); err != nil {
		t.Fatal(err)
	}
	later := before.ModTime().Add(time.Minute)
	if err := os.Chtimes(path, later, later); err != nil {
		t.Fatal(err)
	}
	if err := stamp.verify(tree, nil); err == nil {
		t.Fatal("изменение не замечено")
	}
}

// TestCompareParts проверяет выбор среднего тома, исключение всех томов из
// дерева и отсутствие частичного отчёта после потери одного из них.
func TestCompareParts(t *testing.T) {
	data, err := os.ReadFile(testComparisonZIP(t, "hello"))
	if err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	base := filepath.Join(dir, "data.zip")
	width := (len(data) + 2) / 3
	for i := 0; i < 3; i++ {
		if err := os.WriteFile(fmt.Sprintf("%s.%03d", base, i+1), data[i*width:min((i+1)*width, len(data))], 0600); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.WriteFile(filepath.Join(dir, "hello"), []byte("original"), 0600); err != nil {
		t.Fatal(err)
	}
	var out bytes.Buffer
	if err := compareArchive(&out, []string{base + ".002", dir}); err != nil {
		t.Fatal(err)
	}
	var got hashReport
	if err := json.Unmarshal(out.Bytes(), &got); err != nil || got.Matched != 1 || len(got.Extra)+len(got.Changed)+len(got.Missing) != 0 {
		t.Fatalf("%+v %v", got, err)
	}
	out.Reset()
	if err := os.Remove(base + ".002"); err != nil {
		t.Fatal(err)
	}
	if err := compareArchive(&out, []string{base + ".001", dir}); err == nil || out.Len() != 0 {
		t.Fatal("пропущенный том не обнаружен")
	}
}

// TestCompareParallelZIP проверяет общую карту имён между партиями декодера.
func TestCompareParallelZIP(t *testing.T) {
	names := make([]string, 4097)
	for i := range names {
		names[i] = fmt.Sprint(i)
	}
	names[len(names)-1] = names[0]
	src := testComparisonZIP(t, names...)
	var out bytes.Buffer
	if err := compareArchive(&out, []string{src, t.TempDir()}); err == nil || out.Len() != 0 {
		t.Fatal("дубликат между партиями не обнаружен")
	}
}
