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
	// Блок плохо сжимаемых данных дополняет повторяющиеся образцы.
	noise := make([]byte, blockSize)
	rand.New(rand.NewSource(42)).Read(noise)
	for _, level := range []int{1, 5, 9} {
		// Один буфер содержит сжатый поток, второй — ожидаемую распаковку.
		var encoded, expected bytes.Buffer
		// Кэш разделён между сегментами текущего прогона.
		cache := contentCache{}
		for _, part := range [][]byte{noise, noise[:16381], bytes.Repeat([]byte("Zyl"), 30000), noise} {
			// Нативный путь должен вернуть продолжающий сегмент.
			data := cache.encode(part, level, true)
			if len(data) == 0 {
				t.Fatal("кодировщик пропустил тестовый блок")
			}
			encoded.Write(data)
			expected.Write(part)
		}
		encoded.Write([]byte{1, 0, 0, 255, 255})
		// Совместимость проверяется обычным декодером Deflate.
		reader := flate.NewReader(&encoded)
		// Итог сверяется после объединения всех сегментов.
		decoded, err := io.ReadAll(reader)
		reader.Close()
		if err != nil || !bytes.Equal(decoded, expected.Bytes()) {
			t.Fatalf("уровень %d: неверный поток: %v", level, err)
		}
	}
}
