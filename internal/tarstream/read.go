// Последовательное чтение каталога TAR для CLI и просмотрщика. Окончание обхода проверяет поток сжатых данных до конца.
package tarstream

import (
	"archive/tar"
	"bufio"
	"compress/bzip2"
	"fmt"
	"io"
	"os"

	"github.com/klauspost/compress/gzip"
	"github.com/klauspost/compress/zstd"
	"github.com/pierrec/lz4/v4"
	"github.com/ulikunitz/xz"
	"zyl/internal/sevenzip"
)

// TAR последовательно потребляет распакованные блоки. Один декодер хранит одно окно истории; параллельная запись файлов выполняется отдельно.
func decodedStream(input io.Reader, format string, workers int) (io.ReadCloser, error) {
	if format == ".tar.bz2" {
		switch input.(type) {
		case *os.File, fileProgressReader:
			if engine, err := sevenzip.FullEngine(); err == nil {
				return startCodecReader(engine, input, "bzip2", workers)
			}
		}
	}
	if format == ".tar.xz" {
		switch input.(type) {
		case *os.File, fileProgressReader:
			if engine, err := sevenzip.Encoder(); err == nil {
				return startXZReader(engine, input, workers)
			}
		}
	}
	buffered := bufio.NewReaderSize(input, 64<<10)
	switch format {
	case ".tar.xz":
		r, err := xz.NewReader(buffered)
		if err != nil {
			return nil, err
		}
		return io.NopCloser(r), nil
	case ".tar.bz2":
		return io.NopCloser(bzip2.NewReader(buffered)), nil
	case ".tar.lz4":
		return io.NopCloser(lz4.NewReader(&lz4FrameInput{src: buffered})), nil
	case ".tar.gz":
		return gzip.NewReader(buffered)
	case ".tar.zst":
		decoder, err := zstd.NewReader(buffered, zstd.WithDecoderConcurrency(1))
		if err != nil {
			return nil, err
		}
		return decoder.IOReadCloser(), nil
	case ".tar":
		return io.NopCloser(buffered), nil
	default:
		return nil, fmt.Errorf("неподдерживаемый формат TAR: %q", format)
	}
}

// Visit передаёт заголовок и содержимое каждой записи обработчику. Читатель действителен только во время вызова.
func Visit(path string, visit func(*tar.Header, io.Reader) error) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	input, err := decodedStream(f, Format(path), 0)
	if err != nil {
		return err
	}
	defer input.Close()
	tr := tar.NewReader(input)
	for {
		h, err := tr.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			return err
		}
		if err := visit(h, tr); err != nil {
			return err
		}
	}
	_, err = io.Copy(io.Discard, input)
	return err
}

// ReadMember выводит обычный файл по полному имени. Повторяющееся имя считается неоднозначным.
func ReadMember(path, name string, output io.Writer) error {
	found := false
	err := Visit(path, func(h *tar.Header, r io.Reader) error {
		if h.Name != name {
			return nil
		}
		if found || h.Typeflag != tar.TypeReg {
			return fmt.Errorf("ожидается один обычный файл: %q", name)
		}
		found = true
		_, err := io.Copy(output, r)
		return err
	})
	if err == nil && !found {
		return os.ErrNotExist
	}
	return err
}
