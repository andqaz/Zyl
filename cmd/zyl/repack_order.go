// Согласует порядок записей последовательного декодера с запросами SDK 7z.
// Пропущенные данные хранятся в ограниченном буфере и одном файле, создаваемом при необходимости.
// Ни одно имя из входного архива не используется как путь временного файла.
package main

import (
	"bytes"
	"fmt"
	"io"
	"iter"
	"os"
	"path/filepath"
	"runtime/debug"
	"zyl/internal/fileprogress"
)

// После передачи заголовков SDK не удерживаем права, даты и функции
// открытия. Декодер выдаёт их заново при последовательном проходе.
type orderKey struct {
	name string
	size uint64
}

type orderedSource struct {
	plan     []orderKey
	next     func() (sevenMember, error, bool)
	position int

	pending   map[int]func() (io.ReadCloser, error)
	resident  uint64
	spill     *os.File
	directory string
	buf       []byte
}

// streamToSeven приостанавливает обход архива на время чтения текущей записи.
// После последнего запроса дочитывает хвост для проверки контрольных сумм.
func streamToSeven(out *os.File, scan memberScan, plan []sevenMember) (result error) {
	next, stop := iter.Pull2(func(yield func(sevenMember, error) bool) {
		err := scan(func(m sevenMember) error {
			if !yield(m, nil) {
				return io.ErrClosedPipe
			}
			return nil
		})
		if err != nil {
			yield(sevenMember{}, err)
		}
	})
	defer stop()
	src := orderedSource{next: next, pending: make(map[int]func() (io.ReadCloser, error)), directory: filepath.Dir(out.Name()), buf: make([]byte, 128<<10)}
	defer func() {
		if src.spill != nil {
			closeErr := src.spill.Close()
			removeErr := os.Remove(src.spill.Name())
			if result == nil {
				result = closeErr
			}
			if result == nil {
				result = removeErr
			}
		}
	}()
	// После индексации крупного архива старые срезы и таблица имён
	// больше не нужны. Освобождаем их до выделения словарей LZMA2.
	if len(plan) >= 32768 && os.Getenv("GOGC") == "" {
		previous := debug.SetGCPercent(40)
		defer debug.SetGCPercent(previous)
		debug.FreeOSMemory()
	}
	if err := encodeSeven(out, plan, &src); err != nil {
		return err
	}
	if _, err := src.advance(len(src.plan)); err != nil {
		return err
	}
	if len(src.pending) != 0 {
		return io.ErrUnexpectedEOF
	}
	if _, err, more := next(); err != nil {
		return err
	} else if more {
		return fmt.Errorf("каталог изменился")
	}
	return nil
}

// prepare освобождает исходный план до выделения больших буферов кодировщика.
func (s *orderedSource) prepare(files []sevenMember) {
	s.plan = make([]orderKey, len(files))
	for i, f := range files {
		s.plan[i] = orderKey{f.Name, f.UncompressedSize64}
	}
}

func (s *orderedSource) send(i int, pipe io.Writer) error {
	key := s.plan[i]
	fileprogress.Current(key.name)
	member, err := s.open(i)
	if err != nil {
		return err
	}
	// Для уже отложенных данных CRC проверена перед сохранением.
	if err = member.transfer(pipe, s.buf); err != nil {
		return fmt.Errorf("%s: %w", key.name, err)
	}
	s.plan[i] = orderKey{}
	return nil
}

func (s *orderedSource) open(i int) (sevenMember, error) {
	if open, ok := s.pending[i]; ok {
		delete(s.pending, i)
		return sevenMember{Name: s.plan[i].name, UncompressedSize64: s.plan[i].size, open: open}, nil
	}
	if i < s.position {
		return sevenMember{}, fmt.Errorf("повторный запрос записи %d", i)
	}
	return s.advance(i)
}

func (s *orderedSource) advance(want int) (sevenMember, error) {
	for s.position < len(s.plan) && s.position <= want {
		i := s.position
		m, err, ok := s.next()
		if err != nil {
			return sevenMember{}, err
		}
		expected := s.plan[i]
		if !ok || m.Name != expected.name || m.UncompressedSize64 != expected.size {
			return sevenMember{}, fmt.Errorf("содержимое исходного архива изменилось")
		}
		s.position++
		if m.mode.IsDir() {
			continue
		}
		if m.UncompressedSize64 == 0 {
			if err := m.transfer(io.Discard, s.buf); err != nil {
				return sevenMember{}, err
			}
			continue
		}
		if i == want {
			return m, nil
		}
		if err := s.hold(i, m); err != nil {
			return sevenMember{}, err
		}
	}
	return sevenMember{}, nil
}

func (s *orderedSource) hold(i int, m sevenMember) error {
	const budget = 2 << 20
	size := m.UncompressedSize64
	if size <= budget-s.resident {
		var data bytes.Buffer
		data.Grow(int(size))
		if err := m.transfer(&data, s.buf); err != nil {
			return err
		}
		s.resident += size
		s.pending[i] = func() (io.ReadCloser, error) {
			s.resident -= size
			return io.NopCloser(bytes.NewReader(data.Bytes())), nil
		}
		return nil
	}
	if s.spill == nil {
		f, err := os.CreateTemp(s.directory, ".zyl-order-*")
		if err != nil {
			return err
		}
		s.spill = f
	}
	offset, err := s.spill.Seek(0, io.SeekCurrent)
	if err != nil {
		return err
	}
	if err = m.transfer(s.spill, s.buf); err != nil {
		return err
	}
	s.pending[i] = func() (io.ReadCloser, error) {
		return io.NopCloser(io.NewSectionReader(s.spill, offset, int64(size))), nil
	}
	return nil
}
