// Машиночитаемый каталог ZIP и 7z для WinUI. Пароль заголовка передаётся через стандартный ввод.
package main

import (
	"archive/tar"
	"archive/zip"
	"encoding/json"
	"errors"
	"fmt"
	sz "github.com/bodgit/sevenzip"
	rar "github.com/nwaples/rardecode/v2"
	"io"
	"os"
	"strings"
	"time"
	"zyl/internal/cab"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
	"zyl/internal/zipname"
)

type memberInfo struct {
	// Полное имя, по которому просмотрщик затем запрашивает запись.
	Name string
	// Распакованный размер в байтах.
	Size uint64
	// Даёт интерфейсу отличить папку от пустого файла.
	Directory bool
	// Определяет необходимость запроса пароля при чтении.
	Encrypted    bool
	CodePage     uint   `json:",omitempty"`
	AutoEncoding string `json:",omitempty"`
	modifiedDay  uint32
}

// catalogDay сохраняет календарную дату источника без пересчёта в другой часовой пояс.
func catalogDay(t time.Time) uint32 {
	if t.IsZero() {
		return 0
	}
	y, m, d := t.Date()
	return uint32(y*10000 + int(m)*100 + d)
}

func encodeCatalog(path string, cp uint, input io.Reader, output io.Writer) error {
	return emitCatalog(path, cp, input, output, writeMembers)
}

func emitCatalog(path string, cp uint, input io.Reader, output io.Writer, emit func(io.Writer, []memberInfo) error) error {
	// Пустой каталог сериализуется как массив, который ожидает просмотрщик.
	entries := []memberInfo{}
	format := tarstream.Detect(path)
	switch format {
	case ".gz", ".xz", ".bz2", ".zst", ".lz4":
		entry, err := singleMember(path, format)
		if err != nil {
			return err
		}
		entries = append(entries, entry)
	case ".tar", ".tar.zst", ".tar.gz", ".tar.xz", ".tar.lz4", ".tar.bz2":
		err := tarstream.Visit(path, func(h *tar.Header, _ io.Reader) error {
			entries = append(entries, memberInfo{Name: h.Name, Size: uint64(h.Size), modifiedDay: catalogDay(h.ModTime), Directory: h.Typeflag == tar.TypeDir})
			return nil
		})
		if err != nil {
			return err
		}
	case ".zip":
		file, err := os.Open(path)
		if err != nil {
			return err
		}
		defer file.Close()
		info, err := file.Stat()
		if err != nil {
			return err
		}
		if cp == 0 {
			if compact := compactZIPCatalog(file, info.Size()); compact != nil {
				return emit(output, compact)
			}
		}
		// Читатель держит открытым файл архива до завершения работы с его центральным каталогом.
		z, err := zip.NewReader(file, info.Size())
		if err != nil {
			return err
		}
		detected := zipname.Detect(z.File)
		if cp == 0 {
			cp = detected
		}
		entries = make([]memberInfo, 0, len(z.File))
		for _, f := range z.File {
			name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
			if err != nil {
				return err
			}
			entries = append(entries, memberInfo{name, f.UncompressedSize64, f.Mode().IsDir(), f.Flags&1 != 0, cp, "", catalogDay(f.Modified)})
		}
		if len(entries) > 0 {
			entries[0].AutoEncoding = zipname.DetectionLabel(z.File, detected)
		}
	case ".iso", ".img", ".wim", ".dmg":
		var err error
		entries, err = engineCatalog(path)
		if err != nil {
			return err
		}
	case ".cab":
		a, err := cab.Open(path)
		if errors.Is(err, cab.ErrUnsupported) {
			entries, err = engineCatalog(path)
			if err != nil {
				return err
			}
			break
		}
		if err != nil {
			return err
		}
		defer a.Close()
		entries = make([]memberInfo, 0, len(a.Files))
		for _, f := range a.Files {
			entries = append(entries, memberInfo{Name: f.Name, Size: uint64(f.Size), modifiedDay: catalogDay(f.Modified)})
		}
	case ".rar":
		collect := func(f *rar.FileHeader) {
			entries = append(entries, memberInfo{Name: f.Name, Size: uint64(max(f.UnPackedSize, 0)), Directory: f.IsDir, modifiedDay: catalogDay(f.ModificationTime), Encrypted: f.Encrypted || f.HeaderEncrypted})
		}
		err := unpack.VisitRAR(path, collect)
		if errors.Is(err, rar.ErrArchiveEncrypted) {
			pass, readErr := io.ReadAll(io.LimitReader(input, 65536))
			if readErr != nil {
				return readErr
			}
			entries = entries[:0]
			err = unpack.VisitRAR(path, collect, rar.Password(strings.TrimRight(string(pass), "\r\n")))
		}
		if err != nil {
			return err
		}
	case ".7z":
		// Ввод пароля ограничен по длине и остаётся вне командной строки.
		pass, err := io.ReadAll(io.LimitReader(input, 65536))
		if err != nil {
			return err
		}
		// Пароль может понадобиться ещё до получения имён записей 7z.
		z, err := sz.OpenReaderWithPassword(path, strings.TrimRight(string(pass), "\r\n"))
		if err != nil {
			var readErr *sz.ReadError
			if errors.As(err, &readErr) && readErr.Encrypted {
				return fmt.Errorf("encrypted 7z header: %w", err)
			}
			return err
		}
		defer z.Close()
		entries = make([]memberInfo, 0, len(z.File))
		for _, f := range z.File {
			entries = append(entries, memberInfo{f.Name, f.UncompressedSize, f.Mode().IsDir(), false, 0, "", catalogDay(f.Modified)})
		}
	default:
		return fmt.Errorf("ZIP / 7z")
	}
	return emit(output, entries)
}

// Для больших каталогов выдаём тот же JSON-массив порциями. На момент
// первой записи все имена уже проверены, ошибки декодирования не оставят
// в канале частичный результат.
func writeMembers(output io.Writer, entries []memberInfo) error {
	const batchSize = 512
	// Только дочерний процесс AppKit запрашивает даты. Формат CLI остаётся прежним.
	withDates := os.Getenv("ZYL_APPKIT_CATALOG") == "1"
	if len(entries) == 0 || (!withDates && len(entries) <= batchSize) {
		return json.NewEncoder(output).Encode(entries)
	}
	first := true
	for len(entries) > 0 {
		n := min(len(entries), batchSize)
		var part []byte
		var err error
		if withDates {
			type datedEntry struct {
				memberInfo
				ModifiedDay uint32 `json:",omitempty"`
			}
			rows := make([]datedEntry, n)
			for i, entry := range entries[:n] {
				rows[i] = datedEntry{entry, entry.modifiedDay}
			}
			part, err = json.Marshal(rows)
		} else {
			part, err = json.Marshal(entries[:n])
		}
		if err != nil {
			return err
		}
		entries = entries[n:]
		if !first {
			part[0] = ','
		}
		first = false
		if len(entries) != 0 {
			part = part[:len(part)-1]
		} else {
			part = append(part, '\n')
		}
		if _, err := output.Write(part); err != nil {
			return err
		}
	}
	return nil
}
