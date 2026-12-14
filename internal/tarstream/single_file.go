// Потоковые кодеки отдельных файлов. CLI передаёт сюда только полезные данные,
// поэтому результат совместим с обычными утилитами без промежуточного TAR.
package tarstream

import (
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"

	"github.com/klauspost/compress/gzip"
	"github.com/klauspost/compress/zstd"
	"zyl/internal/sevenzip"
	"zyl/internal/workload"
)

// SingleFormat определяет кодек одиночного файла с учётом составных расширений TAR.
func SingleFormat(path string) string {
	if Format(path) != "" {
		return ""
	}
	ext := strings.ToLower(filepath.Ext(path))
	switch ext {
	case ".gzip":
		return ".gz"
	case ".gz", ".zst", ".xz", ".bz2", ".lz4":
		return ext
	}
	return ""
}

// SingleFile кодирует или декодирует один обычный файл. Публикацией результата
// управляет вызывающий код после проверки конца потока и закрытия назначения.
func SingleFile(path string, out io.Writer, format string, encode bool, workers, level int, report func(int)) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("ожидается один обычный файл")
	}
	if !encode && info.Size() == 0 {
		return io.ErrUnexpectedEOF
	}
	var src io.Reader = f
	if report != nil {
		src = fileProgressReader{io.TeeReader(f, &byteProgress{total: info.Size(), report: report})}
	}
	if format == ".xz" || format == ".bz2" {
		if cmd := singleCodecCommand(format, encode, workers, level); cmd != nil {
			cmd.Stdin, cmd.Stdout = src, out
			var diagnostic strings.Builder
			cmd.Stderr = &diagnostic
			if err := cmd.Run(); err != nil {
				return fmt.Errorf("%s: %w %s", format, err, strings.TrimSpace(diagnostic.String()))
			}
			return nil
		}
	}
	if !encode {
		reader, err := decodedStream(src, ".tar"+format, workers)
		if err != nil {
			return err
		}
		_, err = io.Copy(out, reader)
		return errors.Join(err, reader.Close())
	}
	var w io.WriteCloser
	switch format {
	case ".gz":
		w, err = gzip.NewWriterLevel(out, level)
	case ".xz":
		w, err = newXZWriter(out, workers, level)
	case ".bz2":
		w, err = newBzip2Writer(out, workers, level)
	case ".lz4":
		w, err = newLZ4Writer(out, workers, level)
	case ".zst":
		if workers == 0 {
			workers = 1
		}
		var enc *zstd.Encoder
		enc, err = zstd.NewWriter(out, zstd.WithEncoderLevel(zstd.EncoderLevelFromZstd(level)), zstd.WithEncoderConcurrency(workers), zstd.WithLowerEncoderMem(true), zstd.WithZeroFrames(true))
		if err == nil {
			enc.ResetContentSize(out, info.Size())
			w = enc
		}
	default:
		return fmt.Errorf("неподдерживаемый поток %q", format)
	}
	if err != nil {
		return err
	}
	_, err = io.Copy(w, src)
	return errors.Join(err, w.Close())
}

// Для обычных файлов кодеку можно передать дескрипторы напрямую. Отдельная
// утилита bzip2 также работает на Unix-системах без полного пакета 7-Zip.
func singleCodecCommand(format string, encode bool, workers, level int) *exec.Cmd {
	var engine, codec string
	var err error
	if format == ".xz" {
		engine, err = sevenzip.Encoder()
		codec = "xz"
	} else {
		engine, err = sevenzip.FullEngine()
		codec = "bzip2"
	}
	if err != nil {
		if format == ".bz2" && encode {
			if bin, e := exec.LookPath("bzip2"); e == nil {
				return exec.Command(bin, fmt.Sprintf("-%d", level), "-c")
			}
		}
		return nil
	}
	if encode && level == 1 {
		workers = workload.BlockWorkers(workers)
	} else if workers == 0 {
		workers = 2
	}
	args := []string{"x", "-t" + codec, "-so", "-si", "-an", sevenzip.ThreadOption(workers)}
	if encode {
		args[0] = "a"
		if level == 1 && workers > 4 && format == ".xz" {
			args = append(args, "-ms=512k", "-m0=LZMA2:d=512k")
		}
		if level == 1 && format == ".bz2" {
			args = append(args, "-md=200000b")
		}
		args = append(args, fmt.Sprintf("-mx=%d", level))
	}
	return exec.Command(engine, args...)
}

// SingleName возвращает локальное имя результата, производное от имени
// контейнера. Встроенные имена gzip могут относиться к чужой файловой системе.
func SingleName(path string) (string, error) {
	name := strings.TrimSuffix(filepath.Base(path), filepath.Ext(path))
	if !filepath.IsLocal(name) || name == "." {
		return "", fmt.Errorf("укажите имя результата командой decompress")
	}
	return name, nil
}
