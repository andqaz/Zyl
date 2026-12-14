// Подбирает параллелизм распаковки ZIP по настоящим группам файлов.
// Измеренные группы остаются в результате. Пробных файлов на диске нет.
package unpack

import "time"

// Размер пробы кратен числу работников, чтобы неполная последняя волна
// меньше искажала скорость. Крупные файлы смещают оценку в сторону Deflate.
func zipSample(groups [][]entry, workers int) (int, int) {
	const minFiles = 768
	const maxMean = 32 << 10
	files := 0
	var size uint64
	for i, g := range groups {
		files += len(g)
		for j := range g {
			size += g[j].size
		}
		if files >= minFiles && (i+1)%workers == 0 {
			if size > uint64(files)*maxMean {
				return 0, 0
			}
			return i + 1, files
		}
	}
	return 0, 0
}

// Для долгого позиционирования на USB не увеличиваем очередь. Даже
// быстрый SSD может временно замедлиться, поэтому сверяем обе скорости.
func zipTrial(ceiling int, cost time.Duration) int {
	if cost >= 3*time.Millisecond {
		return 2
	}
	return ceiling
}

func zipWinner(workers, trial int, before, after time.Duration) int {
	if after <= 0 || before <= 0 {
		return workers
	}
	// Дополнительные потоки оставляем лишь при выигрыше за пределами шума.
	if (trial > workers && after*100 < before*95) || (trial < workers && after*100 <= before*102) {
		return trial
	}
	return workers
}

func adaptiveZIP(groups [][]entry, workers, ceiling int, run func([][]entry, int) error) error {
	if workers < 2 || (workers == 2 && ceiling == workers) {
		return run(groups, workers)
	}
	n, count := zipSample(groups, workers)
	if n == 0 || len(groups) < 3*n {
		return run(groups, workers)
	}
	start := time.Now()
	if err := run(groups[:n], workers); err != nil {
		return err
	}
	cost := time.Since(start) / time.Duration(count)
	groups = groups[n:]
	trial := zipTrial(ceiling, cost)
	if trial == workers {
		return run(groups, workers)
	}
	m, other := zipSample(groups, trial)
	if m == 0 || len(groups) < 2*m {
		return run(groups, workers)
	}
	start = time.Now()
	if err := run(groups[:m], trial); err != nil {
		return err
	}
	next := zipWinner(workers, trial, cost, time.Since(start)/time.Duration(other))
	return run(groups[m:], next)
}
