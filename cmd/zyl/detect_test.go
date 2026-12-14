// Регрессии распознавания GZIP с ошибочным именем. Проверяют общий каталог,
// распаковку и сохранность входа без использования пользовательских данных.
package main

import (
	"bytes"
	"compress/gzip"
	"encoding/json"
	"os"
	"path/filepath"
	"testing"
)

// TestDisguisedGzip воспроизводит обычный GZIP, записанный с расширением ZIP.
func TestDisguisedGzip(t *testing.T) {
	payload := bytes.Repeat([]byte("данные"), 300)
	var buf bytes.Buffer
	zw := gzip.NewWriter(&buf)
	zw.Name = "../unsafe"
	if _, err := zw.Write(payload); err != nil {
		t.Fatal(err)
	}
	if err := zw.Close(); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"store23.zip", "store23.GZIP", "store23.tar.gz", "store23", "store23.cab"} {
		t.Run(name, func(t *testing.T) {
			dir := t.TempDir()
			path := filepath.Join(dir, name)
			data := bytes.Clone(buf.Bytes())
			if err := os.WriteFile(path, data, 0600); err != nil {
				t.Fatal(err)
			}
			var catalog bytes.Buffer
			if err := encodeCatalog(path, 0, bytes.NewReader(nil), &catalog); err != nil {
				t.Fatal(err)
			}
			var entries []memberInfo
			if err := json.Unmarshal(catalog.Bytes(), &entries); err != nil {
				t.Fatal(err)
			}
			if len(entries) != 1 || entries[0].Size != uint64(len(payload)) || !filepath.IsLocal(entries[0].Name) {
				t.Fatal(entries)
			}
			out := filepath.Join(dir, "out")
			if err := extractCommand([]string{"--", path, out}); err != nil {
				t.Fatal(err)
			}
			for file, want := range map[string][]byte{path: data, filepath.Join(out, entries[0].Name): payload} {
				got, err := os.ReadFile(file)
				if err != nil || !bytes.Equal(got, want) {
					t.Fatalf("%s: %v", file, err)
				}
			}
			data[len(data)-8] ^= 1
			if err := os.WriteFile(path, data, 0600); err != nil {
				t.Fatal(err)
			}
			bad := filepath.Join(dir, "damaged")
			if err := extractCommand([]string{"--", path, bad}); err == nil {
				t.Fatal("accepted invalid CRC")
			}
			if _, err := os.Stat(bad); !os.IsNotExist(err) {
				t.Fatal("published corrupt data")
			}
		})
	}
}
