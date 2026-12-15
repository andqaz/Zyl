// Адаптеры последовательной конвертации TAR, RAR и 7z.
// Читатель текущей записи живёт только до возврата из обработчика.
package main

import (
	"archive/tar"
	"errors"
	"fmt"
	sz "github.com/bodgit/sevenzip"
	rar "github.com/nwaples/rardecode/v2"
	"io"
	"io/fs"
	"math"
	"os"
	"os/exec"
	"runtime/debug"
	"strings"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
)

type memberScan func(func(sevenMember) error) error

// collectPlan не удерживает открытые декодеры после прохода по каталогу.
func collectPlan(scan memberScan) ([]sevenMember, error) {
	var plan []sevenMember
	var total uint64
	index := repackIndex{seen: make(map[string]bool)}
	err := scan(func(m sevenMember) error {
		if m.UncompressedSize64 > math.MaxInt64-total || !index.add(m.Name) {
			return errRepackFallback
		}
		total += m.UncompressedSize64
		plan = append(plan, m)
		return nil
	})
	if err != nil {
		return nil, err
	}
	if total == 0 || !index.validParents() {
		return nil, errRepackFallback
	}
	return plan, nil
}

func sourceScan(path, format string, metadata, compact bool) memberScan {
	return func(visit func(sevenMember) error) error {
		emit := func(m sevenMember) error {
			if m.mode.IsDir() {
				if m.UncompressedSize64 != 0 {
					return errRepackFallback
				}
				m.Name = strings.TrimSuffix(m.Name, "/") + "/"
			} else if !m.mode.IsRegular() || strings.HasSuffix(m.Name, "/") {
				return errRepackFallback
			}
			if metadata {
				m.open = nil
				if m.checksum != nil {
					sum := *m.checksum
					m.checksum = &sum
				}
			}
			return visit(m)
		}
		switch format {
		case ".rar":
			return scanRAR(path, metadata, compact, emit)
		case ".7z":
			z, err := sz.OpenReader(path)
			if err != nil {
				return errRepackFallback
			}
			defer z.Close()
			return scanSeven(path, z, metadata, emit)
		default:
			return tarstream.Visit(path, func(h *tar.Header, r io.Reader) error { return tarMember(h, r, emit) })
		}
	}
}

func scanRAR(path string, metadata, compact bool, emit func(sevenMember) error) error {
	return readRARMembers(path, metadata, compact, "", nil, emit)
}

func readRARMembers(path string, metadata, compact bool, password string, parts fs.FS, emit func(sevenMember) error) error {
	member := func(h *rar.FileHeader, r io.Reader) error {
		if ((h.Encrypted || h.HeaderEncrypted) && password == "") || h.UnKnownSize || h.UnPackedSize < 0 || h.LinkType != 0 || h.Version != 0 || h.Mode()&fs.ModeSymlink != 0 {
			return errRepackFallback
		}
		return emit(sevenMember{Name: h.Name, mode: h.Mode(), Modified: h.ModificationTime, UncompressedSize64: uint64(h.UnPackedSize), open: func() (io.ReadCloser, error) { return io.NopCloser(r), nil }})
	}
	if metadata {
		var failure error
		err := unpack.VisitRAR(path, func(h *rar.FileHeader) {
			if failure == nil {
				failure = member(h, nil)
			}
		})
		if err != nil {
			return errRepackFallback
		}
		return failure
	}
	var reader *rar.ReadCloser
	var err error
	if parts != nil {
		options := []rar.Option{rar.FileSystem(parts), rar.BufferSize(128 << 10)}
		if password != "" {
			options = append(options, rar.Password(password))
		}
		reader, err = rar.OpenReader(path, options...)
		if errors.Is(err, rar.ErrBadVolumeNumber) || errors.Is(err, fs.ErrNotExist) || errors.Is(err, fs.ErrPermission) {
			return err
		}
	} else {
		reader, err = unpack.OpenConversionRAR(path, compact)
	}
	if err != nil {
		return errRepackFallback
	}
	// Возвращаем память словаря до запуска независимого теста архива.
	// Для solid RAR размер окна часто составляет десятки МиБ.
	defer debug.FreeOSMemory()
	defer reader.Close()
	for {
		h, err := reader.Next()
		if err == io.EOF {
			return nil
		}
		if errors.Is(err, rar.ErrArchiveEncrypted) || errors.Is(err, rar.ErrArchivedFileEncrypted) {
			return errRepackFallback
		}
		if err != nil {
			return err
		}
		if err = member(h, reader); err != nil {
			return err
		}
	}
}

// scanSeven читает solid-блоки штатным декодером ровно один раз. Проверка
// длины и CRC на границе каждой записи защищает от несовпадения порядка.
func scanSeven(path string, z *sz.ReadCloser, metadata bool, emit func(sevenMember) error) error {
	return sevenMembers(path, z.File, metadata, "", emit)
}

func sevenMembers(path string, files []*sz.File, metadata bool, password string, emit func(sevenMember) error) error {
	return decodeMembers(path, metadata, password, func(stream io.Reader) error {
		for _, f := range files {
			const reparse = 0x400
			if f.Attributes&reparse != 0 || f.UncompressedSize > math.MaxInt64 || (f.UncompressedSize != 0 && f.CRC32 == 0) {
				return errRepackFallback
			}
			open := func() (io.ReadCloser, error) {
				return io.NopCloser(io.LimitReader(stream, int64(f.UncompressedSize))), nil
			}
			if err := emit(sevenMember{f.Name, f.UncompressedSize, f.Modified, f.Mode(), open, &f.CRC32}); err != nil {
				return err
			}
		}

		return nil
	})
}

// decodeMembers передаёт данные декодера без записи на диск. Не публикуем
// результат до проверки кода выхода, включая проверку пароля и целостности.
func decodeMembers(path string, metadata bool, password string, visit func(io.Reader) error) error {
	var stream io.ReadCloser
	var cmd *exec.Cmd
	if !metadata {
		engine, err := sevenzip.Decoder()
		if err != nil {
			return errRepackFallback
		}
		cmd = exec.Command(engine, "x", "-so", "-bso0", "-bsp0", "-spd", "-mmt=1", "-sccUTF-8", "--", path)
		// Пустая строка вместо EOF позволяет отличить зашифрованные данные
		// с открытым каталогом от отмены декодирования в WinUI.
		cmd.Stdin = strings.NewReader(password + "\n")
		cmd.Stderr = os.Stderr
		stream, err = cmd.StdoutPipe()
		if err != nil {
			return err
		}
		if err = cmd.Start(); err != nil {
			stream.Close()
			return err
		}
		defer func() {
			if cmd.ProcessState == nil {
				stream.Close()
				_ = cmd.Process.Kill()
				_ = cmd.Wait()
			}
		}()
	}
	if err := visit(stream); err != nil {
		return err
	}
	if metadata {
		return nil
	}
	n, err := io.Copy(io.Discard, stream)
	if err != nil {
		return err
	}
	if err := cmd.Wait(); err != nil {
		return fmt.Errorf("7z: %w", err)
	}
	if n != 0 {
		return fmt.Errorf("7z: лишние данные после последнего файла")
	}
	return nil
}
