// Проверки совместимости общего потока TAR, больших записей и проверки контрольной суммы Zstandard.
package tarstream

import (
	"archive/tar"
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"testing"
	"time"
)

func TestRoundTrip(t *testing.T) {
	source := t.TempDir()
	for name, payload := range map[string][]byte{"данные.txt": []byte("қазақша"), "empty": nil, "large.bin": bytes.Repeat([]byte("0123456789"), 40000)} {
		if err := os.WriteFile(filepath.Join(source, name), payload, 0644); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Mkdir(filepath.Join(source, "каталог"), 0755); err != nil {
		t.Fatal(err)
	}
	for _, format := range []string{".tar", ".tar.zst", ".tar.gz", ".tar.xz", ".tar.lz4"} {
		t.Run(format, func(t *testing.T) {
			var archive bytes.Buffer
			compressed := format != ".tar"
			if err := Pack(source, &archive, format, 4, 1, nil); err != nil {
				t.Fatal(err)
			}
			dest := t.TempDir()
			if err := Extract(bytes.NewReader(archive.Bytes()), dest, format, 4); err != nil {
				t.Fatal(err)
			}
			entries, err := os.ReadDir(source)
			if err != nil {
				t.Fatal(err)
			}
			for _, e := range entries {
				if e.IsDir() {
					info, err := os.Stat(filepath.Join(dest, e.Name()))
					if err != nil || !info.IsDir() {
						t.Fatalf("directory %s: %v", e.Name(), err)
					}
					continue
				}
				want, err := os.ReadFile(filepath.Join(source, e.Name()))
				if err != nil {
					t.Fatal(err)
				}
				got, err := os.ReadFile(filepath.Join(dest, e.Name()))
				if err != nil || !bytes.Equal(want, got) {
					t.Fatalf("%s: %v", e.Name(), err)
				}
			}
			if compressed {
				data := archive.Bytes()
				data[len(data)-1] ^= 1
				if err := Extract(bytes.NewReader(data), t.TempDir(), format, 4); err == nil {
					t.Fatal("accepted invalid checksum")
				}
			}
		})
	}
}

func TestDuplicateMember(t *testing.T) {
	var archive bytes.Buffer
	w := tar.NewWriter(&archive)
	for range 2 {
		if err := w.WriteHeader(&tar.Header{Name: "file", Mode: 0644, Typeflag: tar.TypeReg}); err != nil {
			t.Fatal(err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if err := Extract(&archive, t.TempDir(), ".tar", 4); err == nil {
		t.Fatal("duplicate member accepted")
	}
}

func TestReadAheadStopsOnWriteError(t *testing.T) {
	dir := t.TempDir()
	for i := 0; i < 24; i++ {
		if err := os.WriteFile(filepath.Join(dir, strconv.Itoa(i)), []byte("payload"), 0600); err != nil {
			t.Fatal(err)
		}
	}
	reader, writer := io.Pipe()
	if err := reader.Close(); err != nil {
		t.Fatal(err)
	}
	defer writer.Close()
	done := make(chan error, 1)
	go func() { done <- writeMembers(tar.NewWriter(writer), dir, 4, nil, nil) }()
	select {
	case err := <-done:
		if !errors.Is(err, io.ErrClosedPipe) {
			t.Fatalf("write error: %v", err)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("readers did not stop after write error")
	}
}
