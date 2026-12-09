// Проверяет чтение TAR, разделённого между независимыми потоками XZ.
// Заголовок находится в первом потоке, а данные файла только во втором.
package tarstream

import (
	"archive/tar"
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"testing"

	"github.com/ulikunitz/xz"
	"zyl/internal/sevenzip"
)

// Даже если запись в канал завершилась успешно, ошибка при последнем сбросе
// сжатых данных в приёмник должна завершить упаковку с ошибкой.
func TestXZOutputFailure(t *testing.T) {
	engine, err := sevenzip.Encoder()
	if err != nil {
		t.Skip("нативный кодек XZ недоступен")
	}
	receiver, sink := io.Pipe()
	failure := errors.New("ошибка записи архива")
	_ = receiver.CloseWithError(failure)
	defer sink.Close()
	w, err := startXZWriter(engine, sink, 1, 1)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := w.Write([]byte("проверка буферизации")); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err == nil {
		t.Fatal("закрытие завершилось успешно после отказа приёмника")
	}
}

func TestXZConcatenatedStreams(t *testing.T) {
	name := "ресурсы/мәтін.txt"
	payload := []byte("Содержимое второго потока")
	var raw bytes.Buffer
	tw := tar.NewWriter(&raw)
	if err := tw.WriteHeader(&tar.Header{Name: name, Size: int64(len(payload)), Mode: 0644}); err != nil {
		t.Fatal(err)
	}
	split := raw.Len()
	if _, err := tw.Write(payload); err != nil {
		t.Fatal(err)
	}
	if err := tw.Close(); err != nil {
		t.Fatal(err)
	}
	var compressed bytes.Buffer
	for _, block := range [][]byte{raw.Bytes()[:split], raw.Bytes()[split:]} {
		w, err := xz.NewWriter(&compressed)
		if err != nil {
			t.Fatal(err)
		}
		if _, err = w.Write(block); err != nil {
			t.Fatal(err)
		}
		if err = w.Close(); err != nil {
			t.Fatal(err)
		}
		compressed.Write(make([]byte, 4)) // Выравнивание между потоками разрешено форматом XZ.
	}
	path := filepath.Join(t.TempDir(), "archive.TXZ")
	if err := os.WriteFile(path, compressed.Bytes(), 0600); err != nil {
		t.Fatal(err)
	}
	var output bytes.Buffer
	if err := ReadMember(path, name, &output); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(output.Bytes(), payload) {
		t.Fatalf("получено %q", output.Bytes())
	}
}
