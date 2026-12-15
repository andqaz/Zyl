// Источники сверки ZIP и 7z, включая части .001 и защищённые записи.
// Раскрытые данные передаются только в ограниченный поток для SHA-256.
package main

import (
	"archive/zip"
	"crypto/sha256"
	"fmt"
	"io"
	"math"
	"sync"

	sz "github.com/bodgit/sevenzip"
	"zyl/internal/unpack"
	"zyl/internal/volumes"
	"zyl/internal/workload"
	"zyl/internal/zipname"
)

// Каталог и данные одной серии читаются с первого тома независимо от выбранной части.
func compareSeven(src string, parts *volumes.Reader, pass string) memberScan {
	return func(visit func(sevenMember) error) error {
		if parts != nil {
			z, err := sz.NewReaderWithPassword(parts, parts.Size(), pass)
			if err != nil {
				return err
			}
			return sevenMembers(src, z.File, false, pass, visit)
		}
		z, err := sz.OpenReaderWithPassword(src, pass)
		if err != nil {
			return err
		}
		defer z.Close()
		return sevenMembers(src, z.File, false, pass, visit)
	}
}

func hashZIP(src string, parts *volumes.Reader, cp uint, pass string, stream bool) (map[string][sha256.Size]byte, error) {
	var z *zip.Reader
	var err error
	if parts != nil {
		z, err = zip.NewReader(parts, parts.Size())
	} else {
		var file io.Closer
		z, file, err = unpack.OpenComparisonZIP(src)
		if err == nil {
			defer file.Close()
		}
	}
	if err != nil {
		return nil, err
	}
	if cp == 0 {
		cp = zipname.Detect(z.File)
	}
	for _, f := range z.File {
		if f.Flags&1 != 0 {
			if pass == "" {
				return nil, fmt.Errorf("для защищённого ZIP укажите -password")
			}
			stream = true
			break
		}
	}
	if stream {
		return archiveHashes(streamZIP(src, z.File, cp, pass))
	}
	workers := 1
	if len(z.File) >= 4096 {
		workers = min(8, workload.ExtractWorkers(src, true))
	}
	return hashZIPBatches(z.File, cp, workers)
}

// Для AES-2 поле CRC пустое. В этом случае проверку подлинности выполняет 7-Zip.
func streamZIP(src string, files []*zip.File, cp uint, pass string) memberScan {
	return func(visit func(sevenMember) error) error {
		return decodeMembers(src, false, pass, func(stream io.Reader) error {
			for _, f := range files {
				name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
				if err != nil {
					return err
				}
				if f.UncompressedSize64 > math.MaxInt64 {
					return zip.ErrFormat
				}
				m := sevenMember{Name: name, mode: f.Mode(), UncompressedSize64: f.UncompressedSize64, checksum: &f.CRC32}
				if f.Method == 99 && f.CRC32 == 0 {
					m.checksum = nil
				}
				m.open = func() (io.ReadCloser, error) {
					return io.NopCloser(io.LimitReader(stream, int64(f.UncompressedSize64))), nil
				}
				if err := visit(m); err != nil {
					return err
				}
			}
			return nil
		})
	}
}

// Ограничиваем окно соседними записями. Только основной поток меняет карту
// имён, работники записывают суммы каждый в свою ячейку текущей партии.
func hashZIPBatches(files []*zip.File, cp uint, workers int) (map[string][sha256.Size]byte, error) {
	const batchSize = 256
	type slot struct {
		member sevenMember
		sum    [sha256.Size]byte
		err    error
	}
	index := newComparisonIndex()
	slots := make([]slot, min(batchSize, len(files)))
	var wg sync.WaitGroup
	jobs := make(chan *slot, workers*2)
	defer close(jobs)
	for range workers {
		go func() {
			buf := make([]byte, 64<<10)
			h := sha256.New()
			for item := range jobs {
				h.Reset()
				item.err = item.member.transfer(h, buf)
				h.Sum(item.sum[:0])
				wg.Done()
			}
		}()
	}
	for len(files) > 0 {
		batch := slots[:min(len(files), len(slots))]
		for i := range batch {
			f := files[i]
			files[i] = nil
			name, err := zipname.NameWithCodePage(&f.FileHeader, cp)
			if err != nil {
				return nil, err
			}
			m := sevenMember{Name: name, mode: f.Mode(), UncompressedSize64: f.UncompressedSize64, open: f.Open, checksum: &f.CRC32}
			m.Name, err = index.reserve(m)
			if err != nil {
				return nil, err
			}
			batch[i] = slot{member: m}
		}
		for i := range batch {
			if batch[i].member.Name != "" {
				wg.Add(1)
				jobs <- &batch[i]
			}
		}
		wg.Wait()
		for i := range batch {
			item := &batch[i]
			if item.err != nil {
				return nil, fmt.Errorf("%s: %w", item.member.Name, item.err)
			}
			if item.member.Name != "" {
				index.sums[item.member.Name] = item.sum
			}
		}
		files = files[len(batch):]
	}
	return index.sums, nil
}
