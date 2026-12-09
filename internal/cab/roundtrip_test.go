// Проверяет совместимость каталога и блочного чтения CAB на границах MSZIP.
// Повреждение блока должно обнаруживаться до публикации извлечённых данных.
package cab

import (
	"bytes"
	"io"
	"math/rand"
	"os"
	"path/filepath"
	"testing"
)

func TestMSZIPRoundTripAndChecksum(t *testing.T) {
	root := t.TempDir()
	data := make([]byte, 3*blockSize+17)
	rand.New(rand.NewSource(29)).Read(data)
	name := "Құжат-данные.bin"
	src := filepath.Join(root, name)
	if err := os.WriteFile(src, data, 0600); err != nil {
		t.Fatal(err)
	}
	path := filepath.Join(root, "roundtrip.cab")
	f, err := os.Create(path)
	if err != nil {
		t.Fatal(err)
	}
	if err := Pack(src, f, 2, 6, nil); err != nil {
		t.Fatal(err)
	}
	if err := f.Close(); err != nil {
		t.Fatal(err)
	}
	a, err := Open(path)
	if err != nil {
		t.Fatal(err)
	}
	if len(a.Files) != 1 || a.Files[0].Name != name {
		t.Fatalf("catalog: %+v", a.Files)
	}
	read := func() ([]byte, error) {
		stream, err := a.Stream(0)
		if err != nil {
			return nil, err
		}
		defer stream.Close()
		return io.ReadAll(stream)
	}
	got, err := read()
	if err != nil || !bytes.Equal(data, got) {
		t.Fatalf("round trip: %v", err)
	}
	start := a.Groups[0].start
	if err := a.Close(); err != nil {
		t.Fatal(err)
	}
	f, err = os.OpenFile(path, os.O_RDWR, 0600)
	if err != nil {
		t.Fatal(err)
	}
	var check [1]byte
	if _, err = f.ReadAt(check[:], start); err != nil {
		t.Fatal(err)
	}
	check[0] ^= 1
	if _, err = f.WriteAt(check[:], start); err != nil {
		t.Fatal(err)
	}
	if err := f.Close(); err != nil {
		t.Fatal(err)
	}
	a, err = Open(path)
	if err != nil {
		t.Fatal(err)
	}
	defer a.Close()
	if _, err = read(); err == nil {
		t.Fatal("accepted corrupt CFDATA")
	}
}
