// Сопоставляет пакетную передачу каталога просмотрщику с исходным
// JSON-протоколом, включая границы порций и ошибки канала вывода.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"testing"
)

// TestWriteMembers проверяет точное совпадение байтов протокола.
func TestWriteMembers(t *testing.T) {
	for _, size := range []int{0, 1, 512, 513, 1024, 1025} {
		items := make([]memberInfo, size)
		for i := range items {
			items[i] = memberInfo{Name: "папка/Қазақша & \"файл\"", Size: uint64(i), Encrypted: i%2 == 0}
		}
		var got, want bytes.Buffer
		if err := json.NewEncoder(&want).Encode(items); err != nil {
			t.Fatal(err)
		}
		if err := writeMembers(&got, items); err != nil || !bytes.Equal(got.Bytes(), want.Bytes()) {
			t.Fatalf("размер %d, ошибка %v", size, err)
		}
	}
}

// TestCatalogClosedPipe проверяет остановку при закрытии окна просмотра.
func TestCatalogClosedPipe(t *testing.T) {
	r, w := io.Pipe()
	r.Close()
	defer w.Close()
	if err := writeMembers(w, make([]memberInfo, 513)); !errors.Is(err, io.ErrClosedPipe) {
		t.Fatalf("ошибка вывода %v", err)
	}
}
