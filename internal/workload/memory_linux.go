// Получает из procfs оценку памяти, доступной приложениям Linux.
// Ядро учитывает освобождаемый файловый кэш в поле MemAvailable.
package workload

import (
	"os"
	"strconv"
	"strings"
)

func init() {
	availableMemory = func() uint64 {
		data, err := os.ReadFile("/proc/meminfo")
		if err != nil {
			return 0
		}
		for line := range strings.SplitSeq(string(data), "\n") {
			if value, found := strings.CutPrefix(line, "MemAvailable:"); found {
				fields := strings.Fields(value)
				if len(fields) != 2 || fields[1] != "kB" {
					return 0
				}
				kib, err := strconv.ParseUint(fields[0], 10, 54)
				if err != nil {
					return 0
				}
				// Нулём в планировщике обозначено отсутствие информации.
				return max(1, kib<<10)
			}
		}
		return 0
	}
}
