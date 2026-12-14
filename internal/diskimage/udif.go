// Завершает поток несжатого UDIF. Карта blkx описывает один непрерывный диапазон
// ISO-секторов; контрольные суммы относятся к данным и карте, а не к XML.
package diskimage

import (
	"crypto/rand"
	"encoding/base64"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"io"
)

func finishUDIF(w io.Writer, size int64, crc uint32) error {
	if size <= 0 || size%512 != 0 {
		return fmt.Errorf("некратный сектору размер образа %d", size)
	}
	sectors := uint64(size / 512)
	put32, put64 := binary.BigEndian.PutUint32, binary.BigEndian.PutUint64
	block := make([]byte, 284)
	copy(block, "mish")
	put32(block[4:], 1)
	put64(block[16:], sectors)
	put32(block[36:], 0xffffffff)
	put32(block[64:], 2)
	put32(block[68:], 32)
	put32(block[72:], crc)
	put32(block[200:], 2)
	put32(block[204:], 1)
	put64(block[220:], sectors)
	put64(block[236:], uint64(size))
	put32(block[244:], 0xffffffff)
	put64(block[252:], sectors)
	plist := fmt.Sprintf(`<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>resource-fork</key><dict><key>blkx</key><array><dict><key>Attributes</key><string>0x0050</string><key>ID</key><string>-1</string><key>Name</key><string>whole disk (ISO9660)</string><key>Data</key><data>%s</data></dict></array></dict></dict></plist>`, base64.StdEncoding.EncodeToString(block))
	trailer := make([]byte, 512)
	copy(trailer, "koly")
	put32(trailer[4:], 4)
	put32(trailer[8:], 512)
	put32(trailer[12:], 1)
	put64(trailer[32:], uint64(size))
	put32(trailer[56:], 1)
	put32(trailer[60:], 1)
	if _, err := rand.Read(trailer[64:80]); err != nil {
		return err
	}
	put32(trailer[80:], 2)
	put32(trailer[84:], 32)
	put32(trailer[88:], crc)
	put64(trailer[216:], uint64(size))
	put64(trailer[224:], uint64(len(plist)))
	put32(trailer[352:], 2)
	put32(trailer[356:], 32)
	put32(trailer[360:], crc32.ChecksumIEEE(block[72:76]))
	put32(trailer[488:], 2)
	put64(trailer[492:], sectors)
	if _, err := io.WriteString(w, plist); err != nil {
		return err
	}
	_, err := w.Write(trailer)
	return err
}
