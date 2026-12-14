// Сверяет порционную запись со стандартным archive/zip, включая переходы
// ZIP64 и окончание потокового файла. Бенчмарк изолирует память каталога.
package fastzip

import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	"errors"

	"io"
	"math"
	"os"
	"strconv"
	"testing"
)

// writeCatalogSample формирует одинаковые входные заголовки без хранения списка имён.
func writeCatalogSample(t testing.TB, c *catalogWriter, count int, stream bool) {
	t.Helper()
	for i := 0; i < count; i++ {
		h := &zip.FileHeader{Name: "folder/file-" + strconv.Itoa(i) + ".txt"}
		if err := c.next(h); err != nil {
			t.Fatal(err)
		}
		if stream && (i == catalogBatch-1 || i == count-1) {
			h.Method = zip.Deflate
			w, err := c.CreateHeader(h)
			if err != nil {
				t.Fatal(err)
			}
			if _, err = w.Write([]byte("строка")); err != nil {
				t.Fatal(err)
			}
		} else if _, err := c.CreateRaw(h); err != nil {
			t.Fatal(err)
		}
	}
	if err := c.finish(); err != nil {
		t.Fatal(err)
	}
}

// TestCatalogBatches проверяет идентичность архива до и после порога ZIP64.
func TestCatalogBatches(t *testing.T) {
	for _, n := range []int{catalogBatch, catalogBatch + 1, 65534, 65535, 65536} {
		t.Run(strconv.Itoa(n), func(t *testing.T) {
			want, got := sha256.New(), sha256.New()
			writeCatalogSample(t, &catalogWriter{Writer: zip.NewWriter(want)}, n, true)
			c := newCatalogWriter(got)
			defer func() {
				if err := c.cleanup(); err != nil {
					t.Error(err)
				}
			}()
			writeCatalogSample(t, c, n, true)
			if (c.spool == nil) != (n <= catalogBatch) || !bytes.Equal(want.Sum(nil), got.Sum(nil)) {
				t.Fatal("различается ZIP или неверный выбор режима")
			}
		})
	}
}

// TestCatalogOffsets сверяет ZIP64 без выделения гигабайтов под исходный файл.
func TestCatalogOffsets(t *testing.T) {
	for _, offset := range []int64{0, math.MaxUint32 - 20, math.MaxUint32 + 1} {
		var got, want bytes.Buffer
		c := newCatalogWriter(&got)
		c.offset = offset
		c.Writer.SetOffset(offset)
		ref := zip.NewWriter(&want)
		ref.SetOffset(offset)
		for _, z := range []*catalogWriter{{Writer: ref}, c} {
			h := &zip.FileHeader{Name: "large", UncompressedSize64: math.MaxUint32 + 1, Method: zip.Deflate}
			if err := z.next(h); err != nil {
				t.Fatal(err)
			}
			if _, err := z.CreateRaw(h); err != nil {
				t.Fatal(err)
			}
			writeCatalogSample(t, z, catalogBatch, false)
		}
		if err := c.cleanup(); err != nil {
			t.Fatal(err)
		}
		if !bytes.Equal(want.Bytes(), got.Bytes()) {
			t.Fatalf("смещение %d", offset)
		}
	}
}

// TestCatalogFailure проверяет ошибку копирования каталога и удаление временного файла.
func TestCatalogFailure(t *testing.T) {
	c := newCatalogWriter(io.Discard)
	c.batch = catalogBatch
	h := &zip.FileHeader{Name: "item"}
	if err := c.next(h); err != nil {
		t.Fatal(err)
	}
	if _, err := c.CreateRaw(h); err != nil {
		t.Fatal(err)
	}
	if err := c.Flush(); err != nil {
		t.Fatal(err)
	}
	c.output = shortCatalogOutput{}
	if err := c.finish(); !errors.Is(err, io.ErrShortWrite) {
		t.Errorf("ошибка записи: %v", err)
	}
	if err := c.cleanup(); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(c.spool.Name()); !errors.Is(err, os.ErrNotExist) {
		t.Fatal("временный каталог остался на диске")
	}
}

type shortCatalogOutput struct{}

func (shortCatalogOutput) Write([]byte) (int, error) { return 0, io.ErrShortWrite }

// BenchmarkCatalogMillion измеряет запись миллиона пустых файлов в SHA-256.
// Для сравнения пиков памяти каждый режим запускается в отдельном процессе.
func BenchmarkCatalogMillion(b *testing.B) {
	for _, mode := range []string{"standard", "batched"} {
		b.Run(mode, func(b *testing.B) {
			for i := 0; i < b.N; i++ {
				digest := sha256.New()
				c := &catalogWriter{Writer: zip.NewWriter(digest)}
				if mode == "batched" {
					c = newCatalogWriter(digest)
				}
				writeCatalogSample(b, c, 1_000_000, false)
				if err := c.cleanup(); err != nil {
					b.Fatal(err)
				}
				b.Logf("%x", digest.Sum(nil))
			}
		})
	}
}
