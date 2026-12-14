// Проверяет блочное чтение ZIP при конкуренции работников и замене страниц.
// Эталон — чтение тех же диапазонов из исходного среза байтов.
package unpack

import (
	"bytes"
	"io"
	"math/rand/v2"
	"os"
	"path/filepath"
	"sync"
	"testing"
)

// TestZIPSourceReadAt охватывает пересечения границ страниц, EOF и прямые чтения.
func TestZIPSourceReadAt(t *testing.T) {
	data := make([]byte, zipPageBytes*7+13)
	rng := rand.New(rand.NewPCG(71, 43))
	for i := range data {
		data[i] = byte(rng.Uint32())
	}
	path := filepath.Join(t.TempDir(), "data")
	if err := os.WriteFile(path, data, 0600); err != nil {
		t.Fatal(err)
	}
	f, err := os.Open(path)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	src := zipSource{file: f, pages: make([]zipPage, 2)}
	ref := bytes.NewReader(data)
	var wg sync.WaitGroup
	for worker := range 8 {
		wg.Go(func() {
			got, want := make([]byte, zipPageBytes), make([]byte, zipPageBytes)
			for i := range 80 {
				off := int64((worker+i)%8*zipPageBytes + 13)
				if i%2 == 0 {
					off -= 12
				}
				size := []int{1, 29, zipPageBytes/2 - 1, zipPageBytes}[i%4]
				n, err := src.ReadAt(got[:size], off)
				count, expected := ref.ReadAt(want[:size], off)
				if n != count || err != expected || !bytes.Equal(got[:n], want[:count]) {
					t.Errorf("смещение %d, размер %d: %d %v, ожидалось %d %v", off, size, n, err, count, expected)
					return
				}
			}
		})
	}
	wg.Wait()
	if n, err := src.ReadAt(make([]byte, 30), int64(len(data)-3)); n != 3 || err != io.EOF {
		t.Fatalf("конец файла: %d %v", n, err)
	}
	if _, err := src.ReadAt(make([]byte, 1), -1); err == nil {
		t.Fatal("принято отрицательное смещение")
	}
}
