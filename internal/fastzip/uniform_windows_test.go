// Проверяет выбор быстрого профиля и возврат к обычному Deflate
// для сжимаемых данных с равномерным распределением байтов.
package fastzip

import (
	"bytes"
	"compress/flate"
	"io"
	"math/rand"
	"testing"
)

// TestUniformTrial проверяет случайные, неоднородные и периодические данные.
func TestUniformTrial(t *testing.T) {
	data := make([]byte, blockSize)
	rand.New(rand.NewSource(42)).Read(data)
	if !uniformBytes(data) {
		t.Fatal("случайный блок не прошёл отбор")
	}
	clear(data[len(data)-(64<<10):])
	if uniformBytes(data) {
		t.Fatal("пропущен неоднородный хвост")
	}
	for i := range data {
		data[i] = byte(i)
	}
	if !uniformBytes(data) {
		t.Fatal("пропущено равномерное распределение")
	}
	if sparseMatches(data) {
		t.Fatal("не обнаружен период 256 байт")
	}
	if nativeAvailable() {
		want := nativeEncodeInto(data, 5, true, nil)
		if len(want) == 0 || !bytes.Equal(nativeEncode(data, 5, true), want) {
			t.Fatal("потеря качества на повторяющихся данных")
		}
	}
}

// TestSparseMatches проверяет обнаружение локального повтора в случайных данных.
func TestSparseMatches(t *testing.T) {
	data := make([]byte, blockSize)
	rand.New(rand.NewSource(42)).Read(data)
	if !sparseMatches(data) {
		t.Fatal("случайный блок отправлен на повторный поиск")
	}
	if nativeAvailable() {
		got := nativeEncode(data, 5, true)
		if !bytes.Equal(got, storedSegment(data)) {
			t.Fatal("не выбран быстрый путь")
		}
	}
	tail := data[len(data)-8192:]
	copy(tail[4096:], tail[:4096])
	if !uniformBytes(data) || sparseMatches(data) {
		t.Fatal("повтор в конце равномерного блока должен пройти пробное сжатие")
	}
}

// TestStoredSegment проверяет границы LEN и стыковку сегментов независимым декодером.
func TestStoredSegment(t *testing.T) {
	for _, n := range []int{1, 65534, 65535, 65536, blockSize} {
		data := make([]byte, n)
		rand.New(rand.NewSource(42)).Read(data)
		stream := append(storedSegment(data), storedSegment(data)...)
		stream = append(stream, 1, 0, 0, 255, 255)
		reader := flate.NewReader(bytes.NewReader(stream))
		got, err := io.ReadAll(reader)
		if closeErr := reader.Close(); err != nil || closeErr != nil || !bytes.Equal(got, bytes.Repeat(data, 2)) {
			t.Fatalf("сегмент %d байт, чтение %v, закрытие %v", n, err, closeErr)
		}
	}
}
