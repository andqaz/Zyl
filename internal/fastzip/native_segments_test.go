// Проверяет сборку одного потока из нативных блоков разной длины независимым декодером стандартной библиотеки.
package fastzip

import (
	"bytes"
	"compress/flate"
	"io"
	"math/rand"
	"testing"
)

func TestNativeSegments(t *testing.T) {
	if !nativeAvailable() {
		t.Skip("Нативная библиотека отсутствует рядом с тестовым исполняемым файлом")
	}
	noise := make([]byte, blockSize)
	rand.New(rand.NewSource(42)).Read(noise)
	for _, level := range []int{1, 5, 9} {
		var encoded, expected bytes.Buffer
		cache := contentCache{}
		for _, part := range [][]byte{noise, noise[:16381], bytes.Repeat([]byte("Zyl"), 30000), noise} {
			data := cache.encode(part, level, true)
			if len(data) == 0 {
				t.Fatal("кодировщик пропустил тестовый блок")
			}
			encoded.Write(data)
			expected.Write(part)
		}
		encoded.Write([]byte{1, 0, 0, 255, 255})
		reader := flate.NewReader(&encoded)
		decoded, err := io.ReadAll(reader)
		reader.Close()
		if err != nil || !bytes.Equal(decoded, expected.Bytes()) {
			t.Fatalf("уровень %d: неверный поток: %v", level, err)
		}
	}
}
