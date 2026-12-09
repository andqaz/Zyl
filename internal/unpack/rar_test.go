// Проверяет совместимость с прежним форматом RAR и контрольную сумму
// независимо извлекаемой записи без внешних программ или сетевых файлов.
package unpack

import (
	"bytes"
	"encoding/base64"
	"os"
	"path/filepath"
	"testing"
)

func TestRARStoredMemberChecksum(t *testing.T) {
	archive, err := base64.StdEncoding.DecodeString("UmFyIRoHAM+QcwAADQAAAAAAAABZM3QAgC8AFgAAABYAAAACwVA2MQAAIVAUMA8AIAAAAGZvbGRlci9kZW1vLnR4dFp5bCBSQVIgY29tcGF0aWJpbGl0eQoEsHsAAAcA")
	if err != nil {
		t.Fatal(err)
	}
	want := []byte("Zyl RAR compatibility\n")
	p := filepath.Join(t.TempDir(), "legacy.RAR")
	for _, damaged := range []bool{false, true} {
		if damaged {
			archive[bytes.Index(archive, want)] ^= 1
		}
		if err := os.WriteFile(p, archive, 0600); err != nil {
			t.Fatal(err)
		}
		dest := t.TempDir()
		err := Extract(p, dest, 2)
		if damaged {
			if err == nil {
				t.Fatal("не обнаружена ошибка CRC")
			}
			continue
		}
		if err != nil {
			t.Fatal(err)
		}
		got, err := os.ReadFile(filepath.Join(dest, "folder", "demo.txt"))
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("результат %q, ошибка %v", got, err)
		}
	}
}
