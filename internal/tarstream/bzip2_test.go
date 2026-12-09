// Проверяет совместимость TAR.BZ2 с декодером стандартной библиотеки,
// чтение составных расширений и обнаружение повреждения конца архива.
package tarstream

import (
	"bytes"
	"compress/bzip2"
	"io"
	"os"
	"path/filepath"
	"testing"
	"zyl/internal/sevenzip"
)

func TestBzip2MembersAndChecksum(t *testing.T) {
	for _, name := range []string{"data.TAR.BZ2", "data.TBZ2", "data.tbz"} {
		if Format(name) != ".tar.bz2" {
			t.Fatalf("расширение %q", name)
		}
	}
	if _, err := sevenzip.FullEngine(); err != nil {
		t.Skip(err)
	}
	src := t.TempDir()
	name := "данные-мәтін.txt"
	content := bytes.Repeat([]byte("пример"), 16000)
	if err := os.WriteFile(filepath.Join(src, name), content, 0600); err != nil {
		t.Fatal(err)
	}
	var raw bytes.Buffer
	if err := Pack(src, &raw, ".tar", 2, 1, nil); err != nil {
		t.Fatal(err)
	}
	for _, level := range []int{1, 5, 9} {
		var archive bytes.Buffer
		if err := Pack(src, &archive, ".tar.bz2", 2, level, nil); err != nil {
			t.Fatal(err)
		}
		decoded, err := io.ReadAll(bzip2.NewReader(bytes.NewReader(archive.Bytes())))
		if err != nil || !bytes.Equal(decoded, raw.Bytes()) {
			t.Fatalf("уровень %d, TAR повреждён: %v", level, err)
		}
		path := filepath.Join(t.TempDir(), "archive.tbz2")
		if err = os.WriteFile(path, archive.Bytes(), 0600); err != nil {
			t.Fatal(err)
		}
		var member bytes.Buffer
		if err = ReadMember(path, name, &member); err != nil || !bytes.Equal(member.Bytes(), content) {
			t.Fatalf("чтение: %v", err)
		}
		if err = os.Truncate(path, int64(archive.Len()-6)); err != nil {
			t.Fatal(err)
		}
		if err = ReadMember(path, name, io.Discard); err == nil {
			t.Fatal("принят неполный поток BZip2")
		}
	}
}
