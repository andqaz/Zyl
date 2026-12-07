// Проверка независимого параллельного чтения ZIP и сохранения границ файлов.
package unpack

import (
	"archive/zip"
	"bytes"
	"fmt"
	"os"
	"path/filepath"
	"testing"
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
