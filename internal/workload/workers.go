// Пакет workload выбирает число работников ZIP при автоматической настройке.
// Ручные настройки вызывающий код применяет отдельно.
package workload

import "runtime"

const usbLimit = 8

var availableMemory = func() uint64 { return 0 }
var storageLimit = func(string) int { return 16 }

// PackWorkers возвращает бюджет сжатия с учётом CPU и свободной памяти.
func PackWorkers() int {
	return automaticWorkers(runtime.GOMAXPROCS(0), availableMemory())
}

// ZIPOpenWorkers возвращает предел открытий мелких файлов при длительном
// ожидании Windows. При stalled (устойчивые задержки от 2 мс) на мощных
// ПК разрешает больше открытий, сохраняя число кодировщиков и их буферы.
func ZIPOpenWorkers(root string, workers int, stalled bool) int {
	free := availableMemory()
	if workers < 4 || free < 1<<30 || storageLimit(root) < usbLimit {
		return workers
	}
	return zipOpenLimit(workers, runtime.GOMAXPROCS(0), free, stalled)
}

func zipOpenLimit(workers, cpus int, free uint64, stalled bool) int {
	// Дополнительные открытия нужны только при устойчивой задержке.
	// Поддерживаем прежнюю очередь на ПК с небольшим запасом ресурсов.
	if stalled && workers >= 8 && cpus >= 16 && free >= 4<<30 {
		return max(workers, 32)
	}
	return max(workers, min(24, 3*workers))
}

// ExtractWorkers ограничивает параллелизм ZIP. Для больших деревьев
// на Windows учитывает характеристики тома назначения, если они доступны.
func ExtractWorkers(dir string, smallFiles bool) int {
	limit := 8
	if smallFiles && runtime.GOOS == "windows" {
		limit = storageLimit(dir)
	}
	return extractionLimit(runtime.GOMAXPROCS(0), availableMemory(), limit)
}

// ZIPWriteCeiling возвращает верхний предел пробного пула записи ZIP.
// На двух CPU расширение окупается лишь при длинных задержках USB.
// Для диска с механическим позиционированием сохраняем его исходный лимит.
func ZIPWriteCeiling(dir string, workers int) int {
	const maxWriters = 24
	cpus, free := runtime.GOMAXPROCS(0), availableMemory()
	if workers == 2 && cpus == 2 && free >= 512<<20 && storageLimit(dir) == usbLimit {
		return 4
	}
	if workers < 4 || free == 0 {
		return workers
	}
	return max(workers, extractionLimit(cpus, free, min(workers*2, maxWriters)))
}

// TarWriters ограничивает очередь несжатых записей по носителю и памяти.
// Декодер TAR работает отдельно. В ожидании открытия файла на один CPU
// допустимо до четырёх писателей, но не более восьми на всю операцию.
func TarWriters(dir string) int {
	return extractionLimit(4*runtime.GOMAXPROCS(0), availableMemory(), min(8, storageLimit(dir)))
}

func extractionLimit(cpus int, freeBytes uint64, limit int) int {
	// Декодирование требует меньше памяти, чем поиск совпадений Deflate.
	const freePerReader = 128 << 20
	if freeBytes != 0 {
		limit = min(limit, max(1, int(freeBytes/freePerReader)))
	}
	return min(cpus, limit)
}

func automaticWorkers(cpus int, freeBytes uint64) int {
	limit := min(8, cpus)
	if freeBytes == 0 {
		return limit
	}
	// Оставляем запас для ОС, файлового кэша и других задач пользователя.
	// Это порог включения работника, а не размер выделяемого буфера.
	const freePerWorker = 256 << 20
	return min(limit, max(1, int(freeBytes/freePerWorker)))
}

// InflateBudget ограничивает суммарный размер буферов нативного ZIP-декодера
// одной операции. При неизвестном объёме памяти используем умеренный запас.
func InflateBudget() int {
	return inflateBudget(availableMemory())
}

func inflateBudget(free uint64) int {
	const maxBuffers = 192 << 20 // Два блока по 64 МиБ с входом до 32 МиБ каждый.
	if free == 0 {
		return 64 << 20
	}
	return int(min(free/16, maxBuffers))
}

// StreamWorkers выбирает бюджет для потокового ZIP без индекса готовых
// данных на диске. На мощных ПК оставляем ресурсы для второго задания.
func StreamWorkers() int {
	return streamWorkers(runtime.GOMAXPROCS(0), availableMemory())
}

func streamWorkers(cpus int, free uint64) int {
	const maxWorkers = 12
	const freePerWorker = 256 << 20
	if cpus >= 2*maxWorkers && free >= 2*maxWorkers*freePerWorker {
		return maxWorkers
	}
	return automaticWorkers(cpus, free)
}

// ZIPReadAhead определяет число дополнительных блоков чтения для крупных файлов.
func ZIPReadAhead(root string, workers int) int {
	if workers < 3 || availableMemory() < 512<<20 {
		return 0
	}
	// USB и вращающиеся диски сохраняют один блок запаса.
	if storageLimit(root) <= usbLimit || workers < 4 {
		return 1
	}
	return 2
}
