// Проверяет подбор псевдонимов ISO и сохранение порядка данных при
// параллельном чтении файлов для ISO/Joliet и контейнера UDIF.
package diskimage

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"testing"
)

// TestAliasSequence проверяет пересечение исходных имён с уже выданными
// суффиксами и переход к двузначным номерам после усечения основы.
func TestAliasSequence(t *testing.T) {
	used := make(map[string]int)
	base := "ABCDEFGHIJKLMNOPQRSTUVWXYZ12"
	check := func(name, want string) {
		t.Helper()
		ids, err := identifiers(name, false, used)
		if err != nil || string(ids[0]) != want+";1" {
			t.Fatalf("%s: %q, %v", name, ids[0], err)
		}
	}
	check(base+"_a", base)
	check(base[:26]+"_1", base[:26]+"_1")
	for n := 2; n <= 12; n++ {
		suffix := fmt.Sprintf("_%d", n)
		check(base+suffix, base[:28-len(suffix)]+suffix)
	}
}

// TestExtentPipeline проверяет обороты очереди, потоковые файлы,
// выравнивание, остановку при ошибке вывода и изменение размера входа.
func TestExtentPipeline(t *testing.T) {
	dir := t.TempDir()
	var files []*imageEntry
	var want bytes.Buffer
	for i := range 40 {
		size := []int{1, 0, sector, readWindow - 1, readWindow, readWindow + 1, 37}[i%7]
		path := filepath.Join(dir, fmt.Sprint(i))
		data := bytes.Repeat([]byte{byte(i + 1)}, size)
		if err := os.WriteFile(path, data, 0600); err != nil {
			t.Fatal(err)
		}
		info, err := os.Stat(path)
		if err != nil {
			t.Fatal(err)
		}
		files = append(files, &imageEntry{source: path, info: info})
		want.Write(data)
		want.Write(make([]byte, (sector-size%sector)%sector))
	}
	for _, workers := range []int{1, 2, 8} {
		var got bytes.Buffer
		if err := writeExtents(&got, files, workers); err != nil || !bytes.Equal(got.Bytes(), want.Bytes()) {
			t.Fatalf("workers=%d: %v", workers, err)
		}
	}
	reader, writer := io.Pipe()
	if err := reader.Close(); err != nil {
		t.Fatal(err)
	}
	defer writer.Close()
	if err := writeExtents(writer, files, 8); !errors.Is(err, io.ErrClosedPipe) {
		t.Fatalf("ошибка записи: %v", err)
	}
	if err := os.WriteFile(files[1].source, []byte{1}, 0600); err != nil {
		t.Fatal(err)
	}
	if err := writeExtents(io.Discard, files, 8); err == nil {
		t.Fatal("пропущен рост файла")
	}
}
