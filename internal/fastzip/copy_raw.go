// Переносит существующие сжатые записи при добавлении и замене файлов.
// Смещения ZIP64 относятся к старому архиву и должны вычисляться заново.
package fastzip

import (
	"archive/zip"
	"encoding/binary"
	"io"
)

// CopyRawEntry переносит сжатые данные и метаданные в новый ZIP. Ошибки чтения и записи передаются вызывающему коду.
func CopyRawEntry(dst *zip.Writer, entry *zip.File) error {
	return CopyRawEntryBuffer(dst, entry, nil)
}

// CopyRawEntryBuffer переносит запись без пересжатия, используя общий рабочий буфер
// последовательной записи. При nil буфер выделяет io.CopyBuffer. Возвращает ошибки ввода-вывода.
func CopyRawEntryBuffer(dst *zip.Writer, entry *zip.File, buf []byte) error {
	header := entry.FileHeader
	var extra []byte
	fields := header.Extra
	for len(fields) >= 4 {
		end := 4 + int(binary.LittleEndian.Uint16(fields[2:]))
		if end > len(fields) {
			break
		}
		if binary.LittleEndian.Uint16(fields) != 0x0001 {
			extra = append(extra, fields[:end]...)
		}
		fields = fields[end:]
	}
	// Некоторые программы оставляют в конце выравнивание, которое читатель ZIP пропускает.
	header.Extra = append(extra, fields...)
	// Размеры и CRC уже известны. У ZipCrypto этот флаг также выбирает
	// проверочный байт пароля, поэтому у защищённых записей его сохраняем.
	if header.Flags&1 == 0 && (header.Method == zip.Store || header.Method == zip.Deflate) {
		header.Flags &^= 8
	}
	src, err := entry.OpenRaw()
	if err != nil {
		return err
	}
	out, err := dst.CreateRaw(&header)
	if err != nil {
		return err
	}
	written, err := io.CopyBuffer(out, src, buf)
	if err == nil && uint64(written) != entry.CompressedSize64 {
		return io.ErrUnexpectedEOF
	}
	return err
}
