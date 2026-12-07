// Распаковка независимых потоков в закрытый рабочий каталог, принадлежащий вызывающей команде.
package unpack

import (
	"context"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
)

// Extract записывает обычные файлы в новый пустой каталог dir. workers ограничивает число независимых декодеров.
func Extract(path, dir string, workers int) error {
	return ExtractProgress(path, dir, workers, nil)
}

// ExtractProgress распаковывает архив и при наличии наблюдателя сообщает процент записанных данных.
func ExtractProgress(path, dir string, workers int, progress func(int)) error {
	if workers < 0 || workers > 8 {
		return fmt.Errorf("допустимо 0–8 работников")
	}
	if workers == 0 {
		workers = min(8, runtime.GOMAXPROCS(0))
	}
	c, err := openCatalog(path)
	if err != nil {
		return err
	}
	defer c.closer.Close()
	if progress != nil {
		attachProgress(c, progress)
	}
	// Все имена из архива разрешаются относительно открытого каталога назначения.
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	for _, e := range c.directories {
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		if err := root.MkdirAll(name, 0755); err != nil {
			return err
		}
	}
	ctx, cancel := context.WithCancelCause(context.Background())
	defer cancel(nil)
	if handled, err := nativeStreams(ctx, cancel, path, root, c.groups, workers); handled {
		if err != nil {
			return err
		}
	} else {
		// Одна задача содержит целую группу: записи общего solid-потока должны читаться по порядку.
		jobs := make(chan []entry)
		// До выхода из функции все читатели должны освободить архив и каталог назначения.
		var wg sync.WaitGroup
		for range min(workers, len(c.groups)) {
			wg.Go(func() {
				for group := range jobs {
					for _, e := range group {
						if ctx.Err() != nil {
							return
						}
						if err := extractFile(root, e); err != nil {
							cancel(fmt.Errorf("%s: %w", e.name, err))
							return
						}
					}
				}
			})
		}
	dispatch:
		for _, group := range c.groups {
			select {
			case jobs <- group:
			case <-ctx.Done():
				break dispatch
			}
		}
		close(jobs)
		wg.Wait()
		if err := context.Cause(ctx); err != nil {
			return err
		}
	}
	// Устанавливаем времена каталогов после создания всех дочерних файлов.
	for _, e := range c.directories {
		name, err := localName(e.name)
		if err != nil {
			return err
		}
		if !e.modified.IsZero() {
			if err := root.Chtimes(name, e.modified, e.modified); err != nil {
				return err
			}
		}
	}
	return nil
}

func localName(name string) (string, error) {
	name = strings.TrimSuffix(name, "/")
	if name == "." || strings.ContainsAny(name, "\\:") {
		return "", fmt.Errorf("непереносимое имя: %q", name)
	}
	return filepath.Localize(name)
}

func extractFile(root *os.Root, e entry) error {
	if !e.mode.IsRegular() {
		return fmt.Errorf("ожидается обычный файл")
	}
	name, err := localName(e.name)
	if err != nil {
		return err
	}
	if err := root.MkdirAll(filepath.Dir(name), 0755); err != nil {
		return err
	}
	r, err := e.open()
	if err != nil {
		return err
	}
	f, err := root.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		r.Close()
		return err
	}
	var out io.Writer = f
	crc := crc32.NewIEEE()
	if e.checkCRC {
		out = io.MultiWriter(f, crc)
	}
	if e.progress != nil {
		out = io.MultiWriter(out, byteCounter(e.progress))
	}
	n, copyErr := io.Copy(out, r)
	readErr := r.Close()
	writeErr := f.Close()
	for _, err := range []error{copyErr, readErr, writeErr} {
		if err != nil {
			return err
		}
	}
	if uint64(n) != e.size || (e.checkCRC && crc.Sum32() != e.crc) {
		return fmt.Errorf("не совпадает размер или CRC")
	}
	if !e.modified.IsZero() {
		if err := root.Chtimes(name, e.modified, e.modified); err != nil {
			return err
		}
	}
	return root.Chmod(name, e.mode.Perm())
}
