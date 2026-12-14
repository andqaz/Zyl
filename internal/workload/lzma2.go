// Планирует ресурсы нативного кодировщика 7z по доступной памяти и CPU.
// Адаптер sevenzip передаёт ограничения LZMA2 до запуска дочернего процесса.
package workload

import "runtime"

// BlockWorkers выбирает степень параллелизма для независимых блоков
// быстрых кодеков. Запас памяти учитывает словари и буферы очереди.
func BlockWorkers(requested int) int {
	if requested > 0 {
		return requested
	}
	return blockWorkers(runtime.GOMAXPROCS(0), availableMemory())
}

func blockWorkers(cpus int, free uint64) int {
	const reservePerThread = 128 << 20
	limit := min(24, max(1, cpus))
	if free == 0 {
		return min(4, limit)
	}
	return min(limit, max(1, int(free/reservePerThread)))
}

// LZMA2Budget возвращает число потоков и размер словаря в МиБ для уровней
// 5 и 9. Нулевой размер сохраняет словарь 7-Zip. Ручной режим имеет приоритет.
func LZMA2Budget(level, workers int) (threads, dictMiB int) {
	if workers > 0 {
		return workers, 0
	}
	return lzma2Budget(level, runtime.GOMAXPROCS(0), availableMemory())
}

func lzma2Budget(level, cpus int, free uint64) (threads, dictMiB int) {
	const normalThreads = 8
	threads = min(normalThreads, max(1, cpus))
	if free == 0 {
		return threads, 0
	}
	// Одна пара потоков обслуживает один блок BT4. С учётом дерева,
	// хешей и буферов закладываем 16 размеров словаря на блок и
	// оставляем половину доступной памяти другим приложениям.
	const bytesPerDictMiB = 2 * 16 * (1 << 20)
	defaultMiB := 32
	if level == 9 {
		defaultMiB = 256
	}
	budget := free / bytesPerDictMiB
	if budget >= uint64(defaultMiB) {
		// На больших входах LZMA2 запускает по паре потоков на блок.
		// Дополнительные блоки разрешаем только с запасом для ввода,
		// вывода и второго задания. Размеры блоков выбирает сам кодек.
		const maxThreads = 16
		const minFree = 16 << 30
		if cpus >= maxThreads && free >= minFree {
			threads = maxThreads
		}
		blocks := min(uint64(maxThreads/2), budget/uint64(defaultMiB))
		return min(threads, int(blocks)*2), 0
	}
	// Сначала отказываемся от параллельных блоков, затем уменьшаем
	// словарь до поддерживаемой степени двойки. Это оценка, не квота ОС.
	dictMiB = defaultMiB
	for dictMiB > 1 && uint64(dictMiB) > budget {
		dictMiB /= 2
	}
	return min(threads, 2), dictMiB
}
