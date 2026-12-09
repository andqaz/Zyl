// Проверяет выбор профиля TAR.ZST для каталогов и одиночных файлов при разных уровнях сжатия.
package tarstream

import (
	"fmt"
	"os"
	"path/filepath"
	"testing"

	"github.com/klauspost/compress/zstd"
)

func TestCompressionProfile(t *testing.T) {
	dir := t.TempDir()
	for i := 0; i < sampleFileCount; i++ {
		if err := os.WriteFile(filepath.Join(dir, fmt.Sprintf("%02d", i)), []byte("text"), 0600); err != nil {
			t.Fatal(err)
		}
	}
	if got := compressionProfile(dir, 1); got != zstd.SpeedDefault {
		t.Fatalf("small files: %v", got)
	}
	if got := compressionProfile(dir, 9); got != zstd.SpeedBetterCompression {
		t.Fatalf("explicit level: %v", got)
	}
	path := filepath.Join(dir, "00")
	if err := os.Truncate(path, packReadAheadLimit+1); err != nil {
		t.Fatal(err)
	}
	for _, source := range []string{dir, path} {
		if got := compressionProfile(source, 1); got != zstd.SpeedFastest {
			t.Fatalf("large input %s: %v", source, got)
		}
	}
}
