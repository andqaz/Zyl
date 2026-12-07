// Регрессии потоковой и параллельной упаковки, совместимости имён и выбора методов.
package fastzip

import (
	"archive/zip"
	"bytes"
	"io"
	"math/rand"
	"os"
	"path/filepath"
	"testing"
)

func TestRoundTrip(t *testing.T) {
	// Изолированный набор исходников этого теста.
	root := t.TempDir()
	// Тесту нужна отдельная пустая папка с именем Unicode.
	if err := os.Mkdir(filepath.Join(root, "空"), 0700); err != nil {
		t.Fatal(err)
	}
	// Несжимаемые байты проверяют обработку данных разных профилей.
	noise := make([]byte, 1<<20)
	rand.New(rand.NewSource(7)).Read(noise)
	// Размер пересекает границу потокового пути.
	large := bytes.Repeat([]byte("архив"), memoryEntryLimit/10+42)
	// Эталон сопоставляет Unicode-имя исходному набору байтов.
	files := map[string][]byte{"Қазақша-日本語.txt": large, "random.bin": noise, "zero": nil, "small.txt": bytes.Repeat([]byte("text"), 32768)}
	for name, data := range files {
		// Ошибки подготовки образцов должны быть видны до запуска упаковки.
		if err := os.WriteFile(filepath.Join(root, name), data, 0600); err != nil {
			t.Fatal(err)
		}
	}
	// Архив хранится в памяти до независимого чтения.
	var out bytes.Buffer
	// Проверка чтения имеет смысл только после завершения упаковки.
	if err := Pack(root, &out, 0); err != nil {
		t.Fatal(err)
	}
	// Стандартный читатель проверяет совместимость результата.
	z, err := zip.NewReader(bytes.NewReader(out.Bytes()), int64(out.Len()))
	if err != nil {
		t.Fatal(err)
	}
	if len(z.File) != len(files)+1 {
		t.Fatalf("число записей: %d", len(z.File))
	}
	for _, item := range z.File {
		if item.Name == "空/" {
			continue
		}
		// Ожидаемое содержимое ищем по имени, а не порядку записей.
		want, ok := files[item.Name]
		if !ok {
			t.Fatal(item.Name)
		}
		// Каждая запись читается целиком для проверки распаковки.
		reader, err := item.Open()
		if err != nil {
			t.Fatal(err)
		}
		// Байты от стороннего читателя сравниваются с исходником.
		got, err := io.ReadAll(reader)
		reader.Close()
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("%s: %v", item.Name, err)
		}
		if item.Method != zip.Deflate {
			t.Fatal("ожидался Deflate")
		}
	}
}
