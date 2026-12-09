// Проверяет границы кадров адаптивного LZX независимым декодером 7-Zip.
// На машинах без полного движка пропускается только проверка совместимости.
package cab

import (
	"bytes"
	"math/rand"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"zyl/internal/sevenzip"
)

func TestLongMatchFrameBoundaries(t *testing.T) {
	engine, err := sevenzip.FullEngine()
	if err != nil {
		t.Skip(err)
	}
	for _, distance := range []int{blockSize - 1, blockSize, blockSize + 1, 2*blockSize - 1} {
		testDir := t.TempDir()
		source := filepath.Join(testDir, "данные.bin")
		seed := make([]byte, distance)
		rand.New(rand.NewSource(71)).Read(seed)
		data := bytes.Repeat(seed, 5)
		data = append(data, 0x18, 0xfa, 0x02)
		if err := os.WriteFile(source, data, 0600); err != nil {
			t.Fatal(err)
		}
		path := filepath.Join(testDir, "data.cab")
		out, err := os.Create(path)
		if err != nil {
			t.Fatal(err)
		}
		if err = Pack(source, out, 2, 1, nil); err != nil {
			t.Fatal(err)
		}
		if err = out.Close(); err != nil {
			t.Fatal(err)
		}
		a, err := Open(path)
		if err != nil {
			t.Fatal(err)
		}
		method := a.Groups[0].Method
		a.Close()
		if method&15 != 3 {
			t.Fatalf("distance %d: expected LZX, got %d", distance, method)
		}
		result, err := exec.Command(engine, "x", "-so", "-bsp0", "--", path).Output()
		if err != nil || !bytes.Equal(data, result) {
			t.Fatalf("distance %d: %v, %d decoded bytes", distance, err, len(result))
		}
	}
}
