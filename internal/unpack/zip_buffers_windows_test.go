// Проверяет бюджет нативного ZIP-декодера, владение буфером до закрытия
// и переключение на потоковое чтение при нехватке свободной памяти.
package unpack

import (
	"bytes"
	"io"
	"testing"
)

// TestZIPBufferLifetime проверяет удержание, повторный возврат и вытеснение.
func TestZIPBufferLifetime(t *testing.T) {
	const page = 64 << 10
	pool := &zipBuffers{remaining: 2 * page}
	first := pool.take(page - 10)
	if len(first) != page {
		t.Fatal("неверное округление размера")
	}
	reader := &inflatedBlock{bytes.NewReader(first), pool, first}
	if pool.take(2*page) != nil {
		t.Fatal("занятый буфер выдан повторно")
	}
	reader.Close()
	reader.Close()
	if _, err := reader.Read(make([]byte, 1)); err != io.EOF {
		t.Fatal("доступ к освобождённым данным")
	}
	next := pool.take(page - 1)
	if len(next) != page || &first[0] != &next[0] || len(pool.idle) != 0 {
		t.Fatal("ошибка повторного использования")
	}
	pool.put(next)
	if len(pool.take(page+1)) != 2*page || pool.remaining != 0 || len(pool.idle) != 0 {
		t.Fatal("неверный баланс после вытеснения")
	}
}

// TestZIPWriteLimit проверяет влияние размера файлов и доли нативных записей.
func TestZIPWriteLimit(t *testing.T) {
	pool := &zipBuffers{remaining: 64 << 20, bufferedFiles: 96, largestBuffer: (12 << 20) + 1}
	if pool.writeLimit(96) != 5 || pool.writeLimit(10000) != 0 {
		t.Fatal("неверное ограничение очереди")
	}
	pool.remaining = 1
	if pool.writeLimit(96) != 1 {
		t.Fatal("нет работника для потоковой распаковки")
	}
}

// TestZIPBufferFallback проверяет, что резервное чтение начинается с первого байта.
func TestZIPBufferFallback(t *testing.T) {
	api := inflater()
	if api == nil {
		t.Skip("требуется zyl-deflate.dll рядом с тестом")
	}
	input := bytes.NewReader([]byte("data"))
	reader, err := api.inflate(&zipBuffers{}, input, 4, 100, func() (io.ReadCloser, error) { return io.NopCloser(input), nil })
	if err != nil {
		t.Fatal(err)
	}
	defer reader.Close()
	data, err := io.ReadAll(reader)
	if err != nil || string(data) != "data" {
		t.Fatal("поток потерял начало", err)
	}
}
