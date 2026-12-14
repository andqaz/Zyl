// Пакет tarstream объединяет чтение и запись TAR с потоковым сжатием bzip2, gzip, LZ4, XZ и Zstandard.
package tarstream

import (
	"archive/tar"
	"bufio"
	"errors"
	"fmt"
	"io"
	"runtime"
	"strings"

	"github.com/klauspost/compress/gzip"
	"github.com/klauspost/compress/zstd"
)

// Format возвращает составное расширение поддерживаемого архива или пустую строку.
func Format(name string) string {
	name = strings.ToLower(name)
	if strings.HasSuffix(name, ".tbz") || strings.HasSuffix(name, ".tbz2") {
		return ".tar.bz2"
	}
	if strings.HasSuffix(name, ".txz") {
		return ".tar.xz"
	}
	if strings.HasSuffix(name, ".tgz") || strings.HasSuffix(name, ".tar.gzip") {
		return ".tar.gz"
	}
	for _, ext := range []string{".tar.zst", ".tar.gz", ".tar.xz", ".tar.lz4", ".tar.bz2", ".tar"} {
		if strings.HasSuffix(name, ext) {
			return ext
		}
	}
	return ""
}

// Pack записывает исходный файл или содержимое каталога, сохраняя относительные имена ссылок.
func Pack(source string, output io.Writer, format string, workers, level int, report func(int)) error {
	counter, err := packProgress(source, report)
	if err != nil {
		return err
	}
	var buf *bufio.Writer
	var sink io.Writer = output
	if format != ".tar.xz" && format != ".tar.bz2" {
		bufferSize := 256 << 10
		if (format == ".tar" || format == ".tar.zst") && runtime.GOOS == "windows" {
			// У TAR и Zstandard на быстром уровне стоимость записи может превышать
			// время кодирования. Передаём данные крупными порциями.
			bufferSize = 1 << 20
		}
		buf = bufio.NewWriterSize(output, bufferSize)
		sink = buf
	}
	var enc io.WriteCloser
	var flushLZ4 func() error
	switch format {
	case ".tar":
	case ".tar.bz2":
		enc, err = newBzip2Writer(output, workers, level)
	case ".tar.lz4":
		w, err := newLZ4Writer(buf, workers, level)
		if err != nil {
			return err
		}
		enc = w
		// Ручные границы безопасны у синхронного кодировщика быстрого уровня.
		// Параллельные HC-профили сами управляют временем жизни блоков.
		if level == 1 {
			flushLZ4 = w.Flush
		}
	case ".tar.xz":
		enc, err = newXZWriter(output, workers, level)
	case ".tar.gz":
		enc, err = gzip.NewWriterLevel(buf, level)
	case ".tar.zst":
		encoderWorkers := workers
		if encoderWorkers == 0 {
			// Число читателей не зависит от числа потоков сжатия.
			encoderWorkers = min(4, runtime.GOMAXPROCS(0))
		}
		profile := compressionProfile(source, level)
		options := []zstd.EOption{zstd.WithEncoderConcurrency(encoderWorkers), zstd.WithEncoderLevel(profile)}
		if profile == zstd.SpeedDefault && zstd.EncoderLevelFromZstd(level) == zstd.SpeedFastest {
			// Для адаптивного профиля держим историю на длину одной предварительно
			// прочитанной записи. Явные уровни сохраняют собственные настройки окна.
			options = append(options, zstd.WithWindowSize(packReadAheadLimit))
		}
		enc, err = zstd.NewWriter(buf, options...)
	default:
		return fmt.Errorf("неподдерживаемый формат TAR: %q", format)
	}
	if err != nil {
		return err
	}
	if enc != nil {
		sink = enc
	}
	tw := tar.NewWriter(sink)
	if format == ".tar.bz2" && level == 1 {
		err = writeBzip2Members(tw, source, workers, counter)
	} else {
		err = writeMembers(tw, source, workers, counter, flushLZ4)
	}
	err = errors.Join(err, tw.Close())
	if enc != nil {
		err = errors.Join(err, enc.Close())
	}
	if buf != nil {
		err = errors.Join(err, buf.Flush())
	}
	return err
}
