// Проверка дерева обычных файлов по внешнему JSON со значениями SHA-256.
// Команда hash открывает только имена из обхода корня, без перехода по ссылкам.
package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"io/fs"
	"os"
	"strings"
	"sync"
	"zyl/internal/workload"
)

func readManifest(input io.Reader) (map[string][sha256.Size]byte, error) {
	decoder := json.NewDecoder(input)
	token, err := decoder.Token()
	if err != nil || token != json.Delim('{') {
		return nil, fmt.Errorf("ожидается объект JSON с контрольными суммами")
	}
	files := make(map[string][sha256.Size]byte)
	for decoder.More() {
		key, err := decoder.Token()
		if err != nil {
			return nil, err
		}
		name, ok := key.(string)
		if !ok || !fs.ValidPath(name) || name == "." || strings.ContainsAny(name, "\\:\x00") {
			return nil, fmt.Errorf("некорректный путь %q", name)
		}
		if _, found := files[name]; found {
			return nil, fmt.Errorf("повтор имени %q", name)
		}
		var value string
		if err := decoder.Decode(&value); err != nil {
			return nil, err
		}
		var sum [sha256.Size]byte
		if len(value) != hex.EncodedLen(len(sum)) {
			return nil, fmt.Errorf("неверная длина SHA-256 для %q", name)
		}
		if _, err := hex.Decode(sum[:], []byte(value)); err != nil {
			return nil, fmt.Errorf("%s: %w", name, err)
		}
		files[name] = sum
	}
	if _, err := decoder.Token(); err != nil {
		return nil, err
	}
	if _, err := decoder.Token(); err != io.EOF {
		return nil, fmt.Errorf("лишние данные после списка SHA-256")
	}
	return files, nil
}

func verifyManifest(path, dir string) (int, error) {
	input, err := os.Open(path)
	if err != nil {
		return 0, err
	}
	defer input.Close()
	files, err := readManifest(input)
	if err != nil {
		return 0, err
	}
	count := len(files)
	err = scanHashes(dir, count, "", func(name string) (hashResult, error) {
		want, ok := files[name]
		if !ok {
			return nil, fmt.Errorf("неожиданный файл или ссылка %q", name)
		}
		delete(files, name)
		return func(got [sha256.Size]byte) error {
			if got != want {
				return fmt.Errorf("SHA-256 не совпадает для %q", name)
			}
			return nil
		}, nil
	})
	if err != nil {
		return 0, err
	}
	for name := range files {
		return 0, fmt.Errorf("отсутствует файл %q", name)
	}
	return count, nil
}

// Обход передаёт каждому работнику отдельный обработчик суммы. Только
// поток обхода меняет состав списка. Нулевой размер означает неизвестный объём.
type hashResult func([sha256.Size]byte) error

func scanHashes(dir string, count int, skip string, prepare func(string) (hashResult, error)) error {
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	tree := root.FS()
	workers := workload.ExtractWorkers(dir, count == 0 || count >= 4096)
	if count > 0 {
		workers = min(count, workers)
	}
	ctx, cancel := context.WithCancelCause(context.Background())
	defer cancel(nil)
	jobs := make(chan hashJob, workers*2)
	var wg sync.WaitGroup
	for range workers {
		wg.Go(func() {
			if err := checkFiles(ctx, tree, jobs); err != nil {
				cancel(err)
			}
		})
	}
	// Только обход изменяет карту. Работники получают копии ожидаемых сумм.
	err = fs.WalkDir(tree, ".", func(name string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		if !d.Type().IsRegular() {
			return fmt.Errorf("неожиданный файл или ссылка %q", name)
		}
		if name == skip {
			return nil
		}
		finish, err := prepare(name)
		if err != nil || finish == nil {
			return err
		}
		select {
		case jobs <- hashJob{name, finish}:
			return nil
		case <-ctx.Done():
			return context.Cause(ctx)
		}
	})
	if err != nil {
		cancel(err)
	}
	close(jobs)
	wg.Wait()
	return context.Cause(ctx)
}

type hashJob struct {
	name   string
	finish hashResult
}

// Каждый работник использует свой буфер и завершает чтение текущего файла
// перед выходом. Корневой каталог остаётся открытым до остановки всего пула.
func checkFiles(ctx context.Context, tree fs.FS, jobs <-chan hashJob) error {
	buf := make([]byte, 128<<10)
	hash := sha256.New()
	for job := range jobs {
		if ctx.Err() != nil {
			return context.Cause(ctx)
		}
		file, err := tree.Open(job.name)
		if err != nil {
			return err
		}
		hash.Reset()
		_, err = io.CopyBuffer(hash, struct{ io.Reader }{file}, buf)
		closeErr := file.Close()
		if err != nil {
			return fmt.Errorf("%s: %w", job.name, err)
		}
		if closeErr != nil {
			return closeErr
		}
		var got [sha256.Size]byte
		hash.Sum(got[:0])
		if err := job.finish(got); err != nil {
			return err
		}
	}
	return nil
}
