// Потоковое извлечение в изолированный каталог с проверкой целостности до публикации.
package tarstream

import (
	"archive/tar"
	"bytes"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strings"
	"sync"
	"time"
	"zyl/internal/workload"
)

// Короткие записи можно выдавать всем писателям сразу. Для средних достаточно
// двух буферов: TAR-читатель заполняет следующий, пока писатель сохраняет предыдущий.
const (
	extractSmallSize  = 32 << 10
	extractMediumSize = 256 << 10
)

type directory struct {
	name     string
	mode     os.FileMode
	modified time.Time
}

// Extract восстанавливает дерево в новом рабочем каталоге. Ссылки создаются после обычных файлов.
func Extract(input io.Reader, dest string, format string, workers int) error {
	return ExtractSelected(input, dest, format, workers, nil)
}

// ExtractSelected читает TAR один раз и восстанавливает совпавшие пути. При nil
// восстанавливает весь архив. Ошибки проверки и записи возвращаются вызывающему коду.
func ExtractSelected(input io.Reader, dest, format string, workers int, include func(string) bool) error {
	root, err := os.OpenRoot(dest)
	if err != nil {
		return err
	}
	defer root.Close()
	stream, err := decodedStream(input, format, workers)
	if err != nil {
		return err
	}
	defer stream.Close()
	tr := tar.NewReader(stream)

	scratch := make([]byte, extractSmallSize)
	var dirs []directory
	var links []archiveLink
	if workers < 1 {
		workers = 4
		if runtime.GOOS == "windows" {
			workers = workload.TarWriters(dest)
		}
	}
	// На Windows одновременно открываем несколько файлов, пока декодер
	// последовательно заполняет ограниченную очередь небольших записей.
	if format == ".tar.bz2" && runtime.GOOS != "windows" && workers > 2 {
		workers = 2
	}
	type job struct {
		name    string
		header  *tar.Header
		data    []byte
		recycle chan<- []byte
	}
	jobs := make(chan job, workers)
	buffers := make(chan []byte, 2*workers+1)
	for range cap(buffers) {
		buffers <- make([]byte, extractSmallSize)
	}
	medium := make(chan []byte, min(6, workers+1))
	for range cap(medium) {
		medium <- nil
	}
	var group sync.WaitGroup
	var writeErr error
	var errorOnce sync.Once
	for range workers {
		group.Go(func() {
			var writer tarFileWriter
			defer writer.close()
			for j := range jobs {
				err := writer.write(root, j.name, j.header, bytes.NewReader(j.data), nil)
				j.recycle <- j.data[:cap(j.data)]
				if err != nil {
					errorOnce.Do(func() { writeErr = err })
				}
			}
		})
	}
	// При ошибке чтения сначала завершаем уже переданные записи.
	finish := sync.OnceFunc(func() { close(jobs); group.Wait() })
	defer finish()
	var streamWriter tarFileWriter
	defer streamWriter.close()
	ensureDir := map[string]bool{".": true}
	mkdir := func(name string) error {
		if ensureDir[name] {
			return nil
		}
		if err := root.MkdirAll(name, 0755); err != nil {
			return err
		}
		ensureDir[name] = true
		return nil
	}
	for {
		h, err := tr.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			return err
		}
		name := filepath.Clean(filepath.FromSlash(h.Name))
		if !filepath.IsLocal(name) {
			return fmt.Errorf("недопустимый путь TAR: %q", h.Name)
		}
		if include != nil && !include(filepath.ToSlash(name)) {
			continue
		}
		if name == "." && h.Typeflag == tar.TypeDir {
			continue
		}
		if err := mkdir(filepath.Dir(name)); err != nil {
			return err
		}
		mode := h.FileInfo().Mode().Perm()
		switch h.Typeflag {
		case tar.TypeDir:
			if err := mkdir(name); err != nil {
				return err
			}
			dirs = append(dirs, directory{name, mode, h.ModTime})
		case tar.TypeReg, tar.TypeRegA:
			if h.Size > extractMediumSize {
				if err := streamWriter.write(root, name, h, tr, scratch); err != nil {
					return err
				}
				continue
			}
			pool := buffers
			if h.Size > extractSmallSize {
				pool = medium
			}
			data := <-pool
			if data == nil {
				data = make([]byte, extractMediumSize)
			}
			data = data[:int(h.Size)]
			if _, err := io.ReadFull(tr, data); err != nil {
				return err
			}
			jobs <- job{name, h, data, pool}
		case tar.TypeLink, tar.TypeSymlink:
			l, err := parseLink(name, h)
			if err != nil {
				return err
			}
			links = append(links, l)
		default:
			return fmt.Errorf("неподдерживаемая запись TAR %q (тип %d)", name, h.Typeflag)
		}
	}
	if _, err = io.Copy(io.Discard, stream); err != nil {
		return err
	}
	finish()
	streamWriter.close()
	if writeErr != nil {
		return writeErr
	}
	if err := restoreLinks(root, links); err != nil {
		return err
	}
	// Заголовок каталога в стороннем TAR может встретиться после его детей.
	// Ограничительные права родителя восстанавливаем последними.
	sort.SliceStable(dirs, func(i, j int) bool {
		return strings.Count(dirs[i].name, string(filepath.Separator)) > strings.Count(dirs[j].name, string(filepath.Separator))
	})
	for _, d := range dirs {
		if err = root.Chmod(d.name, d.mode); err != nil {
			return err
		}
		if !d.modified.IsZero() {
			if err = root.Chtimes(d.name, d.modified, d.modified); err != nil {
				return err
			}
		}
	}
	return nil
}
