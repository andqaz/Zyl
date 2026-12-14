// Проверка независимого параллельного чтения ZIP и сохранения границ файлов.
package unpack

import (
	"archive/zip"
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestParallelZIP(t *testing.T) {
	// Входной архив находится отдельно от каталога назначения.
	source := filepath.Join(t.TempDir(), "input.zip")
	// Тестовый ZIP записывается в новый файл.
	f, err := os.Create(source)
	if err != nil {
		t.Fatal(err)
	}
	// Центральный каталог будет дописан при закрытии ZIP-писателя.
	z := zip.NewWriter(f)
	const count = 16
	for i := range count {
		// Каждая запись имеет отдельное имя для проверки параллельной распаковки.
		w, err := z.Create(fmt.Sprintf("group/entry-%d", i))
		if err != nil {
			t.Fatal(err)
		}
		if _, err = w.Write(bytes.Repeat([]byte{byte(i)}, 65536)); err != nil {
			t.Fatal(err)
		}
	}
	if err = z.Close(); err != nil {
		t.Fatal(err)
	}
	if err = f.Close(); err != nil {
		t.Fatal(err)
	}
	// Изолированная папка не содержит результатов предыдущих прогонов.
	dest := t.TempDir()
	if err = Extract(source, dest, 8); err != nil {
		t.Fatal(err)
	}
	for i := range count {
		// Содержимое каждого файла проверяется после завершения всех работников.
		got, err := os.ReadFile(filepath.Join(dest, fmt.Sprintf("group/entry-%d", i)))
		if err != nil || !bytes.Equal(got, bytes.Repeat([]byte{byte(i)}, 65536)) {
			t.Fatalf("не совпала запись %d: %v", i, err)
		}
	}
}

// TestLargeZIPDestinations проверяет переключение между корнем и вложенным
// каталогом при разборе больших групп и отказ от замены существующего файла.
func TestLargeZIPDestinations(t *testing.T) {
	if testing.Short() {
		t.Skip("создание 4096 файлов")
	}
	const count = 4096
	var archive bytes.Buffer
	z := zip.NewWriter(&archive)
	stamp := time.Unix(1700000000, 0).UTC()
	name := func(i int) string {
		prefix := ""
		if (i/128)%2 == 1 {
			prefix = "Папка/"
		}
		return fmt.Sprintf("%sҚұжат-%04d.bin", prefix, i)
	}
	for i := range count {
		w, err := z.CreateHeader(&zip.FileHeader{Name: name(i), Method: zip.Store, Modified: stamp})
		if err != nil {
			t.Fatal(err)
		}
		if _, err = fmt.Fprint(w, i); err != nil {
			t.Fatal(err)
		}
	}
	if err := z.Close(); err != nil {
		t.Fatal(err)
	}
	source := filepath.Join(t.TempDir(), "mixed.zip")
	if err := os.WriteFile(source, archive.Bytes(), 0600); err != nil {
		t.Fatal(err)
	}
	dest := t.TempDir()
	if err := Extract(source, dest, 4); err != nil {
		t.Fatal(err)
	}
	for i := range count {
		path := filepath.Join(dest, name(i))
		got, err := os.ReadFile(path)
		if err != nil || string(got) != fmt.Sprint(i) {
			t.Fatalf("%s: %q, %v", path, got, err)
		}
		if i%128 == 0 {
			if info, err := os.Stat(path); err != nil || !info.ModTime().Equal(stamp) {
				t.Fatalf("%s: %v, %v", path, info, err)
			}
		}
	}
	conflict := t.TempDir()
	first := filepath.Join(conflict, name(0))
	if err := os.WriteFile(first, []byte("original"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := Extract(source, conflict, 4); !errors.Is(err, os.ErrExist) {
		t.Fatalf("конфликт имён: %v", err)
	}
	if data, err := os.ReadFile(first); err != nil || string(data) != "original" {
		t.Fatalf("изменён исходный файл: %q, %v", data, err)
	}
}

// TestTarRootPrefix проверяет пути ZIP и 7z, записанные Windows tar.
func TestTarRootPrefix(t *testing.T) {
	var c catalog
	for _, name := range []string{".", "./", "./folder/"} {
		c.addDirectory(entry{name: name})
	}
	if len(c.directories) != 1 || c.directories[0].name != "./folder/" {
		t.Fatal("ошибка обработки корневой записи")
	}
	if name, err := localName("./folder/file"); err != nil || name != filepath.Join("folder", "file") {
		t.Fatalf("путь %q: %v", name, err)
	}
	for _, name := range []string{".", "./", "./../outside", "./a/../outside", ".//abs", "./C:/file", "./folder//file"} {
		if _, err := localName(name); err == nil {
			t.Errorf("принят путь %q", name)
		}
	}
}
