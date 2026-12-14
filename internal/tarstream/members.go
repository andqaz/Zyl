// Подготавливает заголовки и читает небольшие файлы параллельно, сохраняя порядок записей TAR.
package tarstream

import (
	"archive/tar"
	"errors"
	"io"
	"os"
	"path/filepath"
	"sync"
	"zyl/internal/fileprogress"
	"zyl/internal/sourcebytes"
)

type member struct {
	path   string
	header *tar.Header
	data   []byte
	err    error
	ready  chan struct{}
}

func prepare(source, path string, d os.DirEntry) (*member, error) {
	name, err := filepath.Rel(source, path)
	if err != nil {
		return nil, err
	}
	if name == "." {
		if d.IsDir() {
			return nil, nil
		}
		name = filepath.Base(path)
	}
	info, err := d.Info()
	if err != nil {
		return nil, err
	}
	var link string
	if info.Mode()&os.ModeSymlink != 0 {
		link, err = os.Readlink(path)
		if err != nil {
			return nil, err
		}
	}
	if !info.Mode().IsRegular() && !info.IsDir() && link == "" {
		return nil, errors.New("неподдерживаемый тип записи: " + name)
	}
	h, err := tar.FileInfoHeader(info, filepath.ToSlash(link))
	if err != nil {
		return nil, err
	}
	h.Name = filepath.ToSlash(name)

	return &member{path: path, header: h, ready: make(chan struct{})}, nil
}

type memberWalk func(string, func(*member) error) error

func walkMembers(source string, visit func(*member) error) error {
	return filepath.WalkDir(source, func(path string, d os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		m, err := prepare(source, path, d)
		if err != nil || m == nil {
			return err
		}
		return visit(m)
	})
}

func writeMembers(tw *tar.Writer, source string, workers int, counter *byteProgress, flushLZ4 func() error) error {
	return writeMemberStream(tw, source, workers, counter, flushLZ4, walkMembers, packReadAheadLimit)
}

// Один лишний байт выявляет рост файла. Размер повторно сверяет писатель TAR.
func readMember(path string, data []byte) ([]byte, error) {
	if n, err, handled := sourcebytes.ReadTinyFile(path, data); handled {
		return data[:n], err
	}
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	n, err := io.ReadFull(f, data)
	if err == io.EOF || err == io.ErrUnexpectedEOF {
		err = nil
	}
	return data[:n], errors.Join(err, f.Close())
}

func writeMemberStream(tw *tar.Writer, source string, workers int, counter *byteProgress, flushLZ4 func() error, walk memberWalk, readLimit int64) error {
	var payload io.Writer = tw
	if counter != nil {
		payload = io.MultiWriter(tw, counter)
	}
	var blocks *lz4MemberWriter
	if flushLZ4 != nil {
		blocks = &lz4MemberWriter{out: payload, flush: flushLZ4}
		payload = blocks
	}
	if workers < 1 {
		workers = 4
	}
	jobs := make(chan *member, workers)
	ordered := make(chan *member, 2*workers)
	stop := make(chan struct{})
	buffers := newReadAheadBuffers(workers)
	var group sync.WaitGroup
	for i := 0; i < workers; i++ {
		group.Add(1)
		go func() {
			defer group.Done()
			for m := range jobs {
				if m.header.Typeflag == tar.TypeReg && m.header.Size <= readLimit {
					data := buffers.take(int(m.header.Size) + 1)
					m.data, m.err = readMember(m.path, data)
				}
				close(m.ready)
			}
		}()
	}
	walked := make(chan error, 1)
	go func() {
		err := walk(source, func(m *member) error {
			select {
			case jobs <- m:
			case <-stop:
				return io.ErrClosedPipe
			}
			select {
			case ordered <- m:
				return nil
			case <-stop:
				return io.ErrClosedPipe
			}
		})
		close(jobs)
		close(ordered)
		walked <- err
	}()
	defer func() { close(stop); group.Wait() }()
	var scratch []byte
	for m := range ordered {
		<-m.ready
		if m.err != nil {
			return m.err
		}
		if m.header.Typeflag == tar.TypeReg {
			fileprogress.Current(m.header.Name)
		}
		if err := tw.WriteHeader(m.header); err != nil {
			return err
		}
		if m.header.Typeflag != tar.TypeReg {
			continue
		}
		if blocks != nil {
			blocks.begin(m.header.Size)
		}
		if m.header.Size <= readLimit {
			if int64(len(m.data)) != m.header.Size {
				return io.ErrUnexpectedEOF
			}
			_, err := payload.Write(m.data)
			buffers.put(m.data)
			if err != nil {
				return err
			}
			continue
		}
		f, err := os.Open(m.path)
		if err != nil {
			return err
		}
		if scratch == nil {
			scratch = make([]byte, 256<<10)
		}
		_, err = io.CopyBuffer(payload, struct{ io.Reader }{f}, scratch)
		if err = errors.Join(err, f.Close()); err != nil {
			return err
		}
	}
	return <-walked
}
