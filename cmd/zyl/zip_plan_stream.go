// Потоковый обмен планом между compare и update-zip. В памяти при чтении
// остаются только выбранные записи. Контрольная сумма охватывает весь план,
// включая пропущенные записи, и позволяет обнаружить оборванную запись.
package main

import (
	"archive/zip"
	"bufio"
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"hash"
	"io"
	"os"
)

const planMagic = "ZYLPLAN\x01"
const recordSize = 1 + 2 + sha256.Size // действие, длина имени в ZIP, SHA-256

type zipPlanStream struct {
	file   *os.File
	buffer *bufio.Writer
	digest hash.Hash
}

func (p *zipUpdatePlan) createStream() (*zipPlanStream, error) {
	f, err := os.OpenFile(p.path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if err != nil {
		return nil, err
	}
	h := sha256.New()
	w := bufio.NewWriterSize(io.MultiWriter(f, h), 128<<10)
	s := &zipPlanStream{f, w, h}
	header := binary.LittleEndian.AppendUint64([]byte(planMagic), uint64(p.Page))
	if _, err = w.Write(append(header, p.Archive...)); err != nil {
		s.discard()
		return nil, err
	}
	return s, nil
}

// Вызовы из нескольких работников сериализуются блокировкой отчёта.
func (s *zipPlanStream) record(action zipAction, name string, sum [sha256.Size]byte) error {
	if len(name) == 0 || len(name) > 65535 {
		return zip.ErrFormat
	}
	var header [recordSize]byte
	header[0] = byte(action)
	binary.LittleEndian.PutUint16(header[1:], uint16(len(name)))
	copy(header[3:], sum[:])
	if _, err := s.buffer.Write(header[:]); err != nil {
		return err
	}
	_, err := s.buffer.WriteString(name)
	return err
}

func (s *zipPlanStream) discard() {
	if s.file != nil {
		s.file.Close()
		os.Remove(s.file.Name())
	}
}

func (s *zipPlanStream) finish() error {
	if err := s.buffer.Flush(); err != nil {
		return err
	}
	if _, err := s.file.Write(s.digest.Sum(nil)); err != nil {
		return err
	}
	if err := s.file.Close(); err != nil {
		return err
	}
	s.file = nil
	return nil
}

func loadZIPPlan(path string, actions map[string]zipAction) (*zipUpdatePlan, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return nil, err
	}
	const prefix = len(planMagic) + 8
	var header [prefix + 2*sha256.Size]byte
	invalid := errors.New("повреждённый план ZIP или неверный выбор изменений")
	if !info.Mode().IsRegular() || info.Size() < int64(len(header)+sha256.Size) {
		return nil, invalid
	}
	h := sha256.New()
	r := bufio.NewReaderSize(io.TeeReader(io.LimitReader(f, info.Size()-sha256.Size), h), 128<<10)
	if _, err = io.ReadFull(r, header[:]); err != nil {
		return nil, err
	}
	if string(header[:len(planMagic)]) != planMagic {
		return nil, invalid
	}
	p := &zipUpdatePlan{Page: uint(binary.LittleEndian.Uint64(header[len(planMagic):])), Archive: string(header[prefix:]), Files: make(map[string][sha256.Size]byte, len(actions))}
	var rec [recordSize]byte
	name := make([]byte, 65535)
	for {
		if _, err = io.ReadFull(r, rec[:]); err == io.EOF {
			break
		} else if err != nil {
			return nil, err
		}
		n := binary.LittleEndian.Uint16(rec[1:])
		action := zipAction(rec[0])
		if n == 0 || action < addZIP || action > deleteZIP {
			return nil, invalid
		}
		if _, err = io.ReadFull(r, name[:n]); err != nil {
			return nil, err
		}
		if want := actions[string(name[:n])]; want != 0 {
			key := string(name[:n])
			if _, seen := p.Files[key]; seen || want != action {
				return nil, invalid
			}
			p.Files[key] = [sha256.Size]byte(rec[3:])
		}
	}
	var digest [sha256.Size]byte
	if _, err = io.ReadFull(f, digest[:]); err != nil {
		return nil, err
	}
	if len(p.Files) != len(actions) || !bytes.Equal(digest[:], h.Sum(nil)) {
		return nil, invalid
	}
	return p, nil
}
