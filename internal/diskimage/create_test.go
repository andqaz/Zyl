// Интеграционная проверка образов данных через независимый читатель 7-Zip.
// Проверяет сохранение UTF-8 имён, пустых каталогов и содержимого обоих контейнеров.
package diskimage

import (
	"bytes"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"testing"
	"zyl/internal/sevenzip"
)

func TestImageRoundTrip(t *testing.T) {
	engine, err := sevenzip.FullEngine()
	if err != nil {
		t.Skip("требуется полный 7-Zip")
	}
	if runtime.GOOS == "linux" {
		if _, err := exec.LookPath("bsdtar"); err != nil {
			t.Skip("требуется bsdtar")
		}
	}
	dir := t.TempDir()
	src := filepath.Join(dir, "input")
	sub := "Қазақша"
	name := "файл.txt;1"
	if err := os.MkdirAll(filepath.Join(src, sub, "empty"), 0700); err != nil {
		t.Fatal(err)
	}
	data := []byte("ISO and UDIF\n")
	if err := os.WriteFile(filepath.Join(src, sub, name), data, 0600); err != nil {
		t.Fatal(err)
	}
	for _, format := range []string{"iso", "dmg"} {
		t.Run(format, func(t *testing.T) {
			image := filepath.Join(dir, "fixture."+format)
			if err := Create(src, image, 0, nil); err != nil {
				t.Fatal(err)
			}
			if err := Create(src, image, 0, nil); err == nil {
				t.Fatal("перезаписан существующий образ")
			}
			if log, err := exec.Command(engine, "t", "-t"+format, image).CombinedOutput(); err != nil {
				t.Fatalf("%v: %s", err, log)
			}
			out := filepath.Join(dir, format)
			if log, err := exec.Command(engine, "x", "-y", "-o"+out, image).CombinedOutput(); err != nil {
				t.Fatalf("%v: %s", err, log)
			}
			// Полный 7-Zip представляет том HFS отдельным корневым каталогом.
			if runtime.GOOS == "darwin" && format == "dmg" {
				out = filepath.Join(out, "ZYL")
			}
			body, err := os.ReadFile(filepath.Join(out, sub, name))
			if err != nil || !bytes.Equal(body, data) {
				t.Fatalf("содержимое: %v", err)
			}
			empty, err := os.Stat(filepath.Join(out, sub, "empty"))
			if err != nil || !empty.IsDir() {
				t.Fatalf("пустой каталог: %v", err)
			}
		})
	}
}

type largeImageFile struct{ os.FileInfo }

func (largeImageFile) Size() int64 { return (1 << 32) + 123 }

func TestMultiExtentDirectoryRecord(t *testing.T) {
	rootInfo, err := os.Stat(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	fileInfo, err := os.Stat("create.go")
	if err != nil {
		t.Fatal(err)
	}
	root := &imageEntry{info: rootInfo}
	root.parent = root
	entry := &imageEntry{info: largeImageFile{fileInfo}, data: 32}
	entry.names[0] = []byte("DATA.BIN;1")
	root.sorted[0] = []*imageEntry{entry}
	buf := make([]byte, directoryRecords(root, 0, nil))
	directoryRecords(root, 0, buf)
	for range 2 {
		buf = buf[buf[0]:]
	}
	for i, part := range []struct {
		loc, size uint32
		flag      byte
	}{
		{entry.data, maxExtent, 128},
		{entry.data + maxExtent/sector, uint32(entry.info.Size() - maxExtent), 0},
	} {
		if le.Uint32(buf[2:]) != part.loc || be.Uint32(buf[6:]) != part.loc ||
			le.Uint32(buf[10:]) != part.size || be.Uint32(buf[14:]) != part.size ||
			buf[25] != part.flag || !bytes.Equal(buf[33:33+int(buf[32])], entry.names[0]) {
			t.Fatalf("неверная запись экстента %d", i)
		}
		buf = buf[buf[0]:]
	}
}

// TestReadOnlyImages проверяет распознавание IMG и WIM без их добавления
// в форматы создания. Регистр расширения у файлов установщиков различается.
func TestReadOnlyImages(t *testing.T) {
	for _, name := range []string{"Office.img", "Media.IMG", "setup.disk.ImG", "boot.wim", "Install.WIM"} {
		if !Readable(name) || Supported(name) {
			t.Fatalf("неверный режим для %q", name)
		}
	}
	if Readable("office.img.zip") {
		t.Fatal("расширение вложенного имени принято за IMG")
	}
}
