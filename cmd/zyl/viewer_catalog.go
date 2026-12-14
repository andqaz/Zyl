// Передаёт каталог Win32 без промежуточного дерева JSON. Формат ZYC1/ZYC2
// читается в Desktop/ViewerCatalog.cpp. Числа little-endian, строки UTF-8.
package main

import (
	"bufio"
	"encoding/binary"
	"fmt"
	"io"
	"math"
)

func writeViewerCatalog(output io.Writer, entries []memberInfo) error {
	return writeViewerRows(output, entries, false)
}

func writeDatedCatalog(output io.Writer, entries []memberInfo) error {
	return writeViewerRows(output, entries, true)
}

func writeViewerRows(output io.Writer, entries []memberInfo, dated bool) error {
	label := ""
	if len(entries) > 0 {
		label = entries[0].AutoEncoding
	}
	if len(entries) > math.MaxInt32 || len(label) > math.MaxInt32 {
		return fmt.Errorf("слишком большой каталог")
	}
	out := bufio.NewWriterSize(output, 64<<10)
	version := "ZYC1"
	if dated {
		version = "ZYC2"
	}
	header := append(out.AvailableBuffer(), version...)
	header = binary.LittleEndian.AppendUint32(header, uint32(len(entries)))
	header = binary.LittleEndian.AppendUint32(header, uint32(len(label)))
	if _, err := out.Write(header); err != nil {
		return err
	}
	if _, err := out.WriteString(label); err != nil {
		return err
	}
	for _, e := range entries {
		if len(e.Name) > math.MaxInt32 || uint64(e.CodePage) > math.MaxUint32 {
			return fmt.Errorf("неверная запись каталога")
		}
		var flags byte
		if e.Directory {
			flags |= 1
		}
		if e.Encrypted {
			flags |= 2
		}
		row := binary.LittleEndian.AppendUint64(out.AvailableBuffer(), e.Size)
		row = binary.LittleEndian.AppendUint32(row, uint32(e.CodePage))
		if dated {
			row = binary.LittleEndian.AppendUint32(row, e.modifiedDay)
		}
		row = binary.LittleEndian.AppendUint32(row, uint32(len(e.Name)))
		if _, err := out.Write(append(row, flags)); err != nil {
			return err
		}
		if _, err := out.WriteString(e.Name); err != nil {
			return err
		}
	}
	return out.Flush()
}
