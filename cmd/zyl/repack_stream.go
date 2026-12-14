// Передаёт последовательный архив в ZIP либо в обработчик запросов 7z.
// Результат публикуется общим механизмом только после проверки декодера и архива.
package main

import (
	"archive/zip"
	"bytes"
	"fmt"
	"github.com/klauspost/compress/flate"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"zyl/internal/fastzip"
	"zyl/internal/fileprogress"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
)

func repackStream(args []string) error {
	if (len(args) != 3 && len(args) != 4) || runtime.GOOS != "windows" {
		return errRepackFallback
	}
	path, dest := args[0], args[1]
	level, err := strconv.Atoi(args[2])
	if err != nil || level != 1 && level != 5 && level != 9 {
		return errRepackFallback
	}
	format := tarstream.Detect(path)
	if format != ".7z" && format != ".rar" && format != ".tar" && !strings.HasPrefix(format, ".tar.") {
		return errRepackFallback
	}
	var count uint64
	if len(args) == 4 {
		count, err = strconv.ParseUint(args[3], 10, 32)
		if err != nil {
			return err
		}
	}
	attempt := func(compact bool) error {
		scan := sourceScan(path, format, false, compact)
		if filepath.Ext(dest) == ".zip" {
			return writeConversion(dest, func(out *os.File) error { return streamToZIP(out, scan, level, count) })
		}
		if filepath.Ext(dest) != ".7z" || level != 1 {
			return errRepackFallback
		}
		plan, err := collectPlan(sourceScan(path, format, true, false))
		if err != nil {
			return err
		}
		return writeConversion(dest, func(out *os.File) error { return streamToSeven(out, scan, plan) })
	}
	err = attempt(format == ".rar")
	// Первый кандидат уже закрыт и удалён. Ни одна другая ошибка не
	// разрешает повтор, в частности ошибка CRC не маскируется.
	if format == ".rar" && unpack.NeedsFullHistory(err) {
		return attempt(false)
	}
	return err
}

// Один кодировщик Deflate переиспользуется только после закрытия предыдущей записи.
func streamToZIP(out io.Writer, scan memberScan, level int, count uint64) error {
	z := zip.NewWriter(out)
	encoder, err := flate.NewWriter(io.Discard, level)
	if err != nil {
		return err
	}
	z.RegisterCompressor(zip.Deflate, func(dst io.Writer) (io.WriteCloser, error) { encoder.Reset(dst); return encoder, nil })
	index := repackIndex{seen: make(map[string]bool)}
	buf := make([]byte, 128<<10)
	const blockLimit = 256 << 10
	raw := bytes.NewBuffer(make([]byte, 0, blockLimit))
	scratch := make([]byte, blockLimit+4096)
	previous := 0
	err = scan(func(m sevenMember) error {
		if count > 0 {
			percent := int(min(95, uint64(len(index.seen))*95/count))
			if percent > previous {
				printPackProgress(percent)
				previous = percent
			}
		}
		if !index.add(m.Name) || m.UncompressedSize64 > 1<<63-1 {
			return errRepackFallback
		}
		fileprogress.Current(m.Name)
		h := &zip.FileHeader{Name: m.Name, Method: zip.Deflate, Modified: m.Modified, UncompressedSize64: m.UncompressedSize64}
		h.SetMode(m.mode)
		if !m.Modified.IsZero() {
			h.SetModTime(m.Modified)
		}
		// Для небольших записей используем нативный кодировщик обычной упаковки.
		// Сохраняем только заголовок, оба буфера используются повторно.
		if m.UncompressedSize64 <= blockLimit {
			raw.Reset()
			if !m.mode.IsDir() {
				if err := m.transfer(raw, buf); err != nil {
					return fmt.Errorf("%s: %w", m.Name, err)
				}
			}
			data := raw.Bytes()
			h.CRC32 = crc32.ChecksumIEEE(data)
			h.ReaderVersion = 20
			h.CreatorVersion = h.CreatorVersion&0xff00 | 20
			h.Flags = 0x800
			encoded := fastzip.EncodeDeflateBlock(data, scratch, level)
			if encoded == nil || len(encoded) >= len(data) {
				encoded = data
				h.Method = zip.Store
			}
			h.CompressedSize64 = uint64(len(encoded))
			w, err := z.CreateRaw(h)
			if err != nil || len(encoded) == 0 {
				return err
			}
			_, err = w.Write(encoded)
			return err
		}
		w, err := z.CreateHeader(h)
		if err != nil {
			return err
		}
		if err = m.transfer(w, buf); err != nil {
			return fmt.Errorf("%s: %w", m.Name, err)
		}
		return nil
	})
	if err != nil {
		return err
	}
	if !index.validParents() || len(index.seen) == 0 {
		return errRepackFallback
	}
	return z.Close()
}
