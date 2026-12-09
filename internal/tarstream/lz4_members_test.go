// Проверяет, что разбиение LZ4 на границах файлов сохраняет весь поток TAR
// как при предварительном чтении, так и при потоковой записи крупного файла.
package tarstream

import (
	"bytes"
	"io"
	"math/rand"
	"os"
	"path/filepath"
	"testing"

	"github.com/pierrec/lz4/v4"
)

func TestLZ4MemberBlocksPreserveTAR(t *testing.T) {
	dir := t.TempDir()
	random := rand.New(rand.NewSource(431))
	for name, size := range map[string]int{"a": 120, "b": 64 << 10, "c": 17, "d": packReadAheadLimit + 513, "e": 31} {
		data := make([]byte, size)
		_, _ = random.Read(data)
		if err := os.WriteFile(filepath.Join(dir, name), data, 0600); err != nil {
			t.Fatal(err)
		}
	}
	// Один исходный каталог даёт одинаковые заголовки, включая метки времени.
	var plain bytes.Buffer
	if err := Pack(dir, &plain, ".tar", 4, 1, nil); err != nil {
		t.Fatal(err)
	}
	for _, level := range []int{1, 5, 9} {
		var encoded bytes.Buffer
		if err := Pack(dir, &encoded, ".tar.lz4", 4, level, nil); err != nil {
			t.Fatal(err)
		}
		got, err := io.ReadAll(lz4.NewReader(&encoded))
		if err != nil || !bytes.Equal(got, plain.Bytes()) {
			t.Fatalf("уровень %d: поток TAR изменился, ошибка %v", level, err)
		}
	}
}
