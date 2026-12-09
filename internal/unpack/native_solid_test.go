// Проверяет, что параллельная запись solid-блока сохраняет границы записей
// и возвращает ошибку при неполном потоке либо несовпадении CRC.
package unpack

import (
	"bufio"
	"bytes"
	"context"
	"fmt"
	"hash/crc32"
	"os"
	"path/filepath"
	"testing"
)

func TestSolidStreamWriters(t *testing.T) {
	var payload bytes.Buffer
	var files []entry
	contents := make(map[string][]byte)
	for i, size := range []int{0, 17, 1<<20 + 1, 512, 3, 2017} {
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
			err = writeSolidStream(context.Background(), bufio.NewReader(bytes.NewReader(stream)), root, members, 3)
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
