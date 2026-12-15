// Регрессии чтения каталога ZIP64 из неравных частей WinZip.
// Временные тома содержат только проверяемые поля и не требуют внешнего декодера.
package volumes

import (
	"bytes"
	"encoding/binary"
	"os"
	"path/filepath"
	"testing"
)

// TestWinZIPDirectory проверяет переход через границы томов и перевод
// адреса ZIP64 в абсолютный без изменения исходного файла.
func TestWinZIPDirectory(t *testing.T) {
	base := filepath.Join(t.TempDir(), "demo")
	tail := make([]byte, 56+20+22)
	copy(tail, "PK\x06\x06")
	copy(tail[56:], "PK\x06\x07")
	binary.LittleEndian.PutUint32(tail[60:], 2)
	binary.LittleEndian.PutUint32(tail[72:], 3)
	copy(tail[76:], "PK\x05\x06")
	binary.LittleEndian.PutUint16(tail[80:], 2)
	binary.LittleEndian.PutUint16(tail[86:], 65535)
	for ext, data := range map[string][]byte{".z01": []byte("start"), ".z02": []byte("end"), ".zip": tail} {
		if err := os.WriteFile(base+ext, data, 0600); err != nil {
			t.Fatal(err)
		}
	}
	r, err := OpenWinZIP(base + ".z02")
	if err != nil || r == nil {
		t.Fatalf("нет томов: %v", err)
	}
	defer r.Close()
	all := make([]byte, r.Size())
	if _, err = r.ReadAt(all, 0); err != nil {
		t.Fatal(err)
	}
	if string(all[:8]) != "startend" || binary.LittleEndian.Uint64(all[72:]) != 8 || binary.LittleEndian.Uint32(all[80:]) != 1 {
		t.Fatal("неверный адрес ZIP64")
	}
	for i := range all {
		var cell [1]byte
		if _, err = r.ReadAt(cell[:], int64(i)); err != nil || cell[0] != all[i] {
			t.Fatalf("смещение %d", i)
		}
	}
	original, err := os.ReadFile(base + ".zip")
	if err != nil || !bytes.Equal(original, tail) {
		t.Fatal("изменился последний том")
	}
}

// TestWinZIPMissing исключает пропуск тома и выбор постороннего файла.
func TestWinZIPMissing(t *testing.T) {
	base := filepath.Join(t.TempDir(), "demo")
	tail := make([]byte, 22)
	copy(tail, "PK\x05\x06")
	tail[4] = 2
	if err := os.WriteFile(base+".zip", tail, 0600); err != nil {
		t.Fatal(err)
	}
	for _, ext := range []string{".zip", ".z01", ".z03"} {
		if r, err := OpenWinZIP(base + ext); err == nil || r != nil {
			t.Fatalf("принят неполный набор %s", ext)
		}
	}
}
