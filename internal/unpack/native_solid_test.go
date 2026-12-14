// Проверяет, что параллельная запись solid-блока сохраняет границы записей
// и возвращает ошибку при неполном потоке либо несовпадении CRC.
package unpack

import (
	"bufio"
	"bytes"
	"context"
	"errors"
	"fmt"
	"hash/crc32"
	"os"
	"path/filepath"
	"testing"
)

// TestSolidStreamWriters сверяет границы обоих пулов, прямую запись и ошибки декодера.
func TestSolidStreamWriters(t *testing.T) {
	var payload bytes.Buffer
	var files []entry
	contents := make(map[string][]byte)
	for i, size := range []int{0, 17, 16 << 10, 16<<10 + 1, solidQueuedLimit, solidQueuedLimit + 1, 512, 3, 2017} {
		data := bytes.Repeat([]byte{byte(i)}, size)
		name := fmt.Sprintf("nested/%d.bin", i)
		contents[name] = data
		files = append(files, entry{name: name, size: uint64(size), mode: 0600, checkCRC: true, crc: crc32.ChecksumIEEE(data)})
		payload.Write(data)
	}
	for _, mode := range []string{"valid", "truncated", "bad-crc"} {
		t.Run(mode, func(t *testing.T) {
			root, err := os.OpenRoot(t.TempDir())
			if err != nil {
				t.Fatal(err)
			}
			defer root.Close()
			members := append([]entry(nil), files...)
			stream := payload.Bytes()
			switch mode {
			case "truncated":
				stream = stream[:len(stream)-1]
			case "bad-crc":
				members[1].crc++
			}
			err = writeSolidFiles(context.Background(), root, members, 3, bufio.NewReader(bytes.NewReader(stream)), nil)
			if mode != "valid" {
				if err == nil {
					t.Fatal("принят повреждённый блок")
				}
				return
			}
			if err != nil {
				t.Fatal(err)
			}
			for name, want := range contents {
				got, err := os.ReadFile(filepath.Join(root.Name(), filepath.FromSlash(name)))
				if err != nil || !bytes.Equal(got, want) {
					t.Fatalf("%s: %v", name, err)
				}
			}
		})
	}
}

// TestSolidQueueStops проверяет возврат причины отмены и отказ открытия назначения.
func TestSolidQueueStops(t *testing.T) {
	root, err := os.OpenRoot(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	defer root.Close()
	files := make([]entry, 100)
	for i := range files {
		files[i] = entry{name: "same.txt", size: 1, mode: 0600}
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	reader := bytes.NewReader(make([]byte, len(files)))
	if err := writeSolidFiles(ctx, root, files, 3, reader, nil); !errors.Is(err, context.Canceled) || reader.Len() != len(files) {
		t.Fatalf("отмена до чтения: %v, остаток %d", err, reader.Len())
	}
	if err := writeSolidFiles(context.Background(), root, files, 3, reader, nil); !errors.Is(err, os.ErrExist) {
		t.Fatalf("повторное имя: %v", err)
	}
}

// TestSmallSolid проверяет границы автоматического выбора очереди записи.
func TestSmallSolid(t *testing.T) {
	if smallSolid(0, 0) || smallSolid(1023, 1023) || !smallSolid(1024, 32<<20) || smallSolid(1024, 33<<20) {
		t.Fatal("неверный выбор режима для solid-блока")
	}
}
