// Последовательно подаёт записи исходного архива нативному кодировщику 7z.
// Данные идут по каналу stdin. Выход указывает на закрытый для публикации кандидат.
package main

import (
	"archive/zip"
	"bufio"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"io"
	"io/fs"
	"math"
	"os"
	"os/exec"
	"runtime/debug"
	"strings"
	"time"
	"unicode/utf16"
	"zyl/internal/fileprogress"
)

// Данные читаются только по запросу, пока открыт исходный архив.
type sevenMember struct {
	Name               string
	UncompressedSize64 uint64
	Modified           time.Time
	mode               fs.FileMode
	open               func() (io.ReadCloser, error)
	checksum           *uint32
}

func zipPlan(files []*zip.File) []sevenMember {
	plan := make([]sevenMember, len(files))
	for i, f := range files {
		plan[i] = sevenMember{f.Name, f.UncompressedSize64, f.Modified, f.Mode(), f.Open, &f.CRC32}
	}
	return plan
}

const sevenBufferLimit = 32 << 20

// transfer читает до EOF с проверкой длины и CRC, включая нулевую CRC.
// Лишний байт проверяется отдельно, чтобы не нарушить границы записей канала.
func (f sevenMember) transfer(dst io.Writer, buf []byte) error {
	r, err := f.open()
	if err != nil {
		return err
	}
	defer r.Close()
	var sum uint32
	remaining := f.UncompressedSize64
	for {
		n, readErr := r.Read(buf[:min(uint64(len(buf)), remaining+1)])
		if uint64(n) > remaining {
			return zip.ErrFormat
		}
		if n > 0 {
			if f.checksum != nil {
				sum = crc32.Update(sum, crc32.IEEETable, buf[:n])
			}
			written, err := dst.Write(buf[:n])
			if err != nil {
				return err
			}
			if written != n {
				return io.ErrShortWrite
			}
			remaining -= uint64(n)
		}
		if readErr == io.EOF {
			break
		}
		if readErr != nil {
			return readErr
		}
		if n == 0 {
			return io.ErrNoProgress
		}
	}
	if remaining != 0 {
		return io.ErrUnexpectedEOF
	}
	if f.checksum != nil && sum != *f.checksum {
		return zip.ErrChecksum
	}
	return nil
}

func feedSeven(out *os.File, files []sevenMember) error {
	return encodeSeven(out, files, nil)
}

func encodeSeven(out *os.File, files []sevenMember, source *orderedSource) error {
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	var total uint64
	demand := source != nil
	for _, f := range files {
		if f.UncompressedSize64 > math.MaxInt64-total {
			return zip.ErrFormat
		}
		total += f.UncompressedSize64
		demand = demand || f.UncompressedSize64 > 8<<20 || total > sevenBufferLimit
	}

	mode := "--seven-memory-v1"
	if source != nil {
		mode = "--seven-stream-v3"
	} else if demand {
		mode = "--seven-demand-v2"
	}
	child := exec.Command(exe, mode)
	child.Stdout = out
	var requests io.ReadCloser
	if demand {
		requests, err = child.StderrPipe()
		if err != nil {
			return err
		}
		defer requests.Close()
	} else {
		child.Stderr = os.Stderr
	}
	pipe, err := child.StdinPipe()
	if err != nil {
		return err
	}
	if err = child.Start(); err != nil {
		pipe.Close()
		return err
	}
	writer := bufio.NewWriterSize(pipe, 128<<10)
	err = writeSevenInput(writer, files, requests == nil)
	if err == nil {
		err = writer.Flush()
	}
	if err == nil && requests != nil {
		if source == nil {
			err = serveSeven(requests, pipe, files)
		} else {
			source.prepare(files)
			files = nil
			if len(source.plan) >= 32768 && os.Getenv("GOGC") == "" {
				debug.FreeOSMemory()
			}
			seen := make([]bool, len(source.plan))
			for i, k := range source.plan {
				seen[i] = k.size == 0
			}
			err = serveRequests(requests, seen, func(i int) error { return source.send(i, writer) }, writer.Flush)
		}
	}
	closeErr := pipe.Close()
	waitErr := child.Wait()
	if err != nil {
		return err
	}
	if closeErr != nil {
		return closeErr
	}
	return waitErr
}

// writeSevenHeader сериализует одну запись каталога в формате SevenMemory.
// В режиме запросов размер файла занимает два разнесённых слова по 32 бита.
func writeSevenHeader(w *bufio.Writer, f sevenMember, dir, buffered bool) error {
	name := strings.TrimSuffix(f.Name, "/")
	attr := uint32(32)
	if dir {
		attr = 16
	}
	if f.mode.Perm()&0200 == 0 {
		attr |= 1
	}
	// FILETIME хранит интервалы по 100 нс с 1601 года.
	stamp := uint64(f.Modified.Unix()+11644473600)*10000000 + uint64(f.Modified.Nanosecond()/100)
	// Пишем заголовок и путь непосредственно в свободную часть буфера.
	// UTF-16 занимает не больше двух байтов на байт входного UTF-8.
	const headerBytes = 20
	record := w.AvailableBuffer()
	if cap(record) < headerBytes+4+2*len(name) {
		if err := w.Flush(); err != nil {
			return err
		}
		record = w.AvailableBuffer()
	}
	record = binary.LittleEndian.AppendUint32(record, 0)
	record = binary.LittleEndian.AppendUint32(record, uint32(f.UncompressedSize64))
	record = binary.LittleEndian.AppendUint32(record, attr)
	record = binary.LittleEndian.AppendUint64(record, stamp)
	if !buffered {
		record = binary.LittleEndian.AppendUint32(record, uint32(f.UncompressedSize64>>32))
	}
	start := len(record)
	for _, r := range name {
		if r == '/' {
			r = '\\'
		}
		if r > 0xffff {
			high, low := utf16.EncodeRune(r)
			record = binary.LittleEndian.AppendUint16(record, uint16(high))
			r = low
		}
		record = binary.LittleEndian.AppendUint16(record, uint16(r))
	}
	binary.LittleEndian.PutUint32(record, uint32((len(record)-start)/2))
	if _, err := w.Write(record); err != nil {
		return err
	}
	return nil
}

func writeSevenInput(w *bufio.Writer, files []sevenMember, buffered bool) error {
	if err := binary.Write(w, binary.LittleEndian, uint32(len(files))); err != nil {
		return err
	}
	buf := make([]byte, 128<<10)
	previous := 0
	for i, f := range files {
		if buffered {
			fileprogress.Current(f.Name)
		}
		dir := strings.HasSuffix(f.Name, "/")
		if err := writeSevenHeader(w, f, dir, buffered); err != nil {
			return err
		}
		if buffered && !dir {
			if err := f.transfer(w, buf); err != nil {
				return fmt.Errorf("%s: %w", f.Name, err)
			}
		}
		percent := (i + 1) * 45 / len(files)
		if !buffered {
			percent /= 9
		}
		if percent != previous {
			printPackProgress(percent)
			previous = percent
		}
	}
	return nil
}

// serveSeven отдаёт данные в порядке запросов SDK. Служебный канал
// возвращает индексы с меткой, чтобы отличить их от диагностики процесса.
func serveSeven(requests io.Reader, pipe io.Writer, files []sevenMember) error {
	buf := make([]byte, 128<<10)
	seen := make([]bool, len(files))
	for i, f := range files {
		if f.UncompressedSize64 == 0 {
			if !strings.HasSuffix(f.Name, "/") {
				if err := f.transfer(io.Discard, buf); err != nil {
					return err
				}
			}
			seen[i] = true
		}
	}
	return serveRequests(requests, seen, func(index int) error {
		f := files[index]
		fileprogress.Current(f.Name)
		if err := f.transfer(pipe, buf); err != nil {
			return fmt.Errorf("%s: %w", f.Name, err)
		}
		return nil
	}, nil)
}

func serveRequests(requests io.Reader, seen []bool, send func(int) error, flush func() error) error {
	remaining := 0
	for _, done := range seen {
		if !done {
			remaining++
		}
	}
	count := remaining
	previous := 5
	for {
		var frame uint32
		err := binary.Read(requests, binary.LittleEndian, &frame)
		if err == io.EOF && remaining == 0 {
			return nil
		}
		if err != nil {
			return fmt.Errorf("7z: %w", err)
		}
		// Формат пакета согласован с SevenInput: индекс и до 32 соседних файлов.
		request := frame ^ 0x5a790000
		index := int(request & 0x1ffff)
		batch := int(request>>17) + 1
		if batch > 32 || index+batch > len(seen) || (flush == nil && batch > 1) {
			return fmt.Errorf("7z: неверный индекс записи")
		}
		for end := index + batch; index < end; index++ {
			if flush != nil && seen[index] {
				return fmt.Errorf("7z: повторная или пустая запись %d", index)
			}
			if err = send(index); err != nil {
				return err
			}
			if !seen[index] {
				seen[index] = true
				remaining--
				percent := 5 + 85*(count-remaining)/count
				if percent != previous {
					printPackProgress(percent)
					previous = percent
				}
			}
		}
		if flush != nil {
			if err := flush(); err != nil {
				return err
			}
		}
	}
}
