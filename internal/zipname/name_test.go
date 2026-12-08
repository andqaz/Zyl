// Проверяет приоритет источников имени ZIP, в том числе для имён с ASCII-псевдонимом.
// Ожидаемые значения не зависят от текущей кодовой страницы компьютера.
package zipname

import (
	"archive/zip"
	"encoding/binary"
	"hash/crc32"
	"testing"
)

func TestUnicodePath(t *testing.T) {
	const raw = "report.txt"
	const unicodeName = "Құжаттар/Отчёт_日本語_🙂.txt"
	extra := []byte{0x75, 0x70, 0, 0, 1, 0, 0, 0, 0}
	extra = append(extra, []byte(unicodeName)...)
	binary.LittleEndian.PutUint16(extra[2:], uint16(len(extra)-4))
	binary.LittleEndian.PutUint32(extra[5:], crc32.ChecksumIEEE([]byte(raw)))
	for _, tc := range []struct {
		label, name, want string
		flags             uint16
		extra             []byte
	}{
		{"Unicode field", raw, unicodeName, 0, extra},
		{"UTF-8 flag", raw, raw, 1 << 11, extra},
		{"outdated CRC", "renamed.txt", "renamed.txt", 0, extra},
		{"truncated", raw, raw, 0, extra[:6]},
		{"UTF-8 without flag", unicodeName, unicodeName, 0, nil},
	} {
		t.Run(tc.label, func(t *testing.T) {
			got, err := Name(&zip.FileHeader{Name: tc.name, Flags: tc.flags, Extra: tc.extra})
			if err != nil || got != tc.want {
				t.Fatalf("Name = %q, %v; want %q", got, err, tc.want)
			}
		})
	}
	if _, err := Name(&zip.FileHeader{Name: "\xff", Flags: 1 << 11}); err == nil {
		t.Fatal("accepted invalid flagged UTF-8")
	}
}

// Даже при ручном выборе резервной таблицы явно указанное Unicode-имя остаётся приоритетным.
func TestCodePageOverride(t *testing.T) {
	h := zip.FileHeader{Name: string([]byte{0xcf, 0xf0, 0xe8, 0xe2, 0xe5, 0xf2})}
	if got, err := NameWithCodePage(&h, 1251); err != nil || got != "Привет" {
		t.Fatalf("CP1251: %q, %v", got, err)
	}
	h.Name = "Құжат"
	h.Flags = 1 << 11
	if got, err := NameWithCodePage(&h, 932); err != nil || got != h.Name {
		t.Fatalf("UTF-8: %q, %v", got, err)
	}
}
