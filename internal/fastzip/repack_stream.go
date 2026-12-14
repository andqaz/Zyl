// Передаёт крупные записи ZIP без буфера размером с файл.
// Использует штатный декодер архива, проверяет размер и CRC перед публикацией.
package fastzip

import (
	"archive/zip"
	"hash/crc32"
	"io"
	"math"
)

// repackStream сохраняет проверенный Deflate без повторного сжатия.
// При ZIP64 формирование заголовков и дескриптора поручается архивному writer.
func repackStream(z *zip.Writer, src *zip.File, header *zip.FileHeader) error {
	input, err := src.Open()
	if err != nil {
		return err
	}
	defer input.Close()
	raw := src.Method == zip.Deflate && src.CompressedSize64 < math.MaxUint32 && src.UncompressedSize64 < math.MaxUint32
	header.Method = zip.Deflate
	var dst io.Writer = io.Discard
	if !raw {
		dst, err = z.CreateHeader(header)
		if err != nil {
			return err
		}
	}
	checksum := crc32.NewIEEE()
	n, err := io.Copy(io.MultiWriter(dst, checksum), input)
	if err != nil {
		return err
	}
	if uint64(n) != src.UncompressedSize64 || checksum.Sum32() != src.CRC32 {
		return zip.ErrChecksum
	}
	if !raw {
		return nil
	}
	compressed, err := src.OpenRaw()
	if err != nil {
		return err
	}
	header.CompressedSize64 = src.CompressedSize64
	header.CRC32 = src.CRC32
	dst, err = z.CreateRaw(header)
	if err != nil {
		return err
	}
	_, err = io.CopyN(dst, compressed, int64(src.CompressedSize64))
	return err
}
