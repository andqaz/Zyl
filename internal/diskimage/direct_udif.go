// Собирает несжатый UDIF через файловый дескриптор. Системный tar пишет
// файловую систему непосредственно в будущий образ. CRC читается блоками
// из того же файла, после чего к данным дописывается карта UDIF.
package diskimage

import (
	"hash/crc32"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"time"
)

func writeDirectDMG(source string, file *os.File, report func(int)) error {
	var estimate int64
	if report != nil {
		err := filepath.WalkDir(source, func(_ string, d fs.DirEntry, err error) error {
			if err != nil || !d.Type().IsRegular() {
				return err
			}
			info, err := d.Info()
			if err == nil {
				estimate += info.Size()
			}
			return err
		})
		if err != nil {
			return err
		}
	}
	if report == nil || estimate == 0 {
		if err := writeUnixISO(source, file, nil); err != nil {
			return err
		}
	} else {
		done := make(chan error, 1)
		go func() { done <- writeUnixISO(source, file, nil) }()
		ticker := time.NewTicker(100 * time.Millisecond)
		defer ticker.Stop()
		last := 0
	copying:
		for {
			select {
			case err := <-done:
				if err != nil {
					return err
				}
				break copying
			case <-ticker.C:
				if info, err := file.Stat(); err == nil {
					percent := min(95, int(95*float64(info.Size())/float64(estimate)))
					if percent > last {
						report(percent)
						last = percent
					}
				}
			}
		}
		report(95)
	}
	size, err := file.Seek(0, io.SeekCurrent)
	if err != nil {
		return err
	}
	checksum := crc32.NewIEEE()
	reader := io.NewSectionReader(file, 0, size)
	n, err := io.CopyBuffer(checksum, reader, make([]byte, 256<<10))
	if err != nil {
		return err
	}
	if n != size {
		return io.ErrUnexpectedEOF
	}
	return finishUDIF(file, size, checksum.Sum32())
}
