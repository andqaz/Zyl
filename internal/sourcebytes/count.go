// Package sourcebytes измеряет объём обычных файлов для индикатора упаковки.
// Подкаталоги сканируются независимо, символические ссылки не учитываются.
package sourcebytes

import (
	"os"
	"runtime"
	"sync"
)

// Count возвращает суммарный размер обычных файлов под root или ошибку чтения.
// Лимит параллелизма ограничивает нагрузку на диск независимо от глубины дерева.
func Count(root string) (int64, error) {
	info, err := os.Lstat(root)
	if err != nil {
		return 0, err
	}
	if info.Mode().IsRegular() {
		return info.Size(), nil
	}
	if !info.IsDir() {
		return 0, nil
	}

	// Пока дерево не разветвилось, перечисление в вызывающей горутине
	// дешевле запуска пула. Это также покрывает большой плоский каталог.
	var total int64
	for {
		size, children, err := scanDir(root)
		if err != nil {
			return 0, err
		}
		total += size
		if len(children) == 0 {
			return total, nil
		}
		if len(children) > 1 {
			return countBranches(children, total)
		}
		root = children[0]
	}
}

// countBranches распределяет найденные каталоги и дожидается завершения уже
// начатых чтений при ошибке. Очередью и суммой владеет вызывающая горутина.
func countBranches(pending []string, total int64) (int64, error) {
	var err error
	type result struct {
		bytes int64
		dirs  []string
		err   error
	}
	jobs := make(chan string)
	results := make(chan result)
	var workers sync.WaitGroup
	run := func() {
		for path := range jobs {
			size, dirs, err := scanDir(path)
			results <- result{size, dirs, err}
		}
	}
	// Одновременно читаем только независимые каталоги. Ограничение
	// защищает общий диск от чрезмерной очереди на многоядерных системах.
	const maxReaders = 8
	limit := min(maxReaders, runtime.GOMAXPROCS(0))
	active, started := 0, 0
	for len(pending) > 0 || active > 0 {
		for started < min(limit, active+len(pending)) {
			workers.Go(run)
			started++
		}
		var send chan string
		var next string
		if len(pending) > 0 {
			send = jobs
			next = pending[len(pending)-1]
		}
		select {
		case send <- next:
			pending[len(pending)-1] = ""
			pending = pending[:len(pending)-1]
			active++
		case r := <-results:
			active--
			if err != nil {
				continue
			}
			err = r.err
			if err != nil {
				pending = nil
				continue
			}
			total += r.bytes
			pending = append(pending, r.dirs...)
		}
	}
	close(jobs)
	workers.Wait()
	return total, err
}
