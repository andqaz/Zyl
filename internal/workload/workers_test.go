// Проверяет границы автоматического выбора потоков без изменения памяти ОС.
package workload

import (
	"runtime"
	"testing"
)

// TestAutomaticWorkers проверяет автоматический выбор при упаковке.
func TestAutomaticWorkers(t *testing.T) {
	for _, tc := range []struct{ cpus, freeMiB, want int }{
		{24, 0, 8}, {2, 4096, 2}, {8, 1, 1}, {8, 512, 2}, {24, 1024, 4}, {24, 8192, 8},
	} {
		if got := automaticWorkers(tc.cpus, uint64(tc.freeMiB)<<20); got != tc.want {
			t.Errorf("%d CPU, %d MiB: got %d, want %d", tc.cpus, tc.freeMiB, got, tc.want)
		}
	}
}

// TestExtractionLimit проверяет совместное действие трёх ограничений.
func TestExtractionLimit(t *testing.T) {
	for _, tc := range []struct{ cpu, freeMiB, disk, want int }{
		{24, 0, 16, 16}, {24, 8192, 8, 8}, {2, 4096, 16, 2},
		{24, 256, 8, 2}, {24, 10, 16, 1}, {24, 4096, 2, 2},
	} {
		if n := extractionLimit(tc.cpu, uint64(tc.freeMiB)<<20, tc.disk); n != tc.want {
			t.Errorf("%+v: получено %d", tc, n)
		}
	}
}

// TestInflateBudget проверяет запас памяти для ОС и верхнюю границу буферов.
func TestInflateBudget(t *testing.T) {
	for _, tc := range []struct{ free, want int }{{0, 64}, {256, 16}, {1024, 64}, {2048, 128}, {8192, 192}} {
		if got := inflateBudget(uint64(tc.free) << 20); got != tc.want<<20 {
			t.Errorf("%d МиБ свободно, получено %d байт", tc.free, got)
		}
	}
}

// TestStreamWorkers проверяет границы бюджета пары потоковых операций.
func TestStreamWorkers(t *testing.T) {
	for _, tc := range []struct{ cpus, free, want int }{{24, 6144, 12}, {24, 6143, 8}, {23, 8192, 8}, {2, 4096, 2}, {24, 256, 1}, {32, 0, 8}} {
		if got := streamWorkers(tc.cpus, uint64(tc.free)<<20); got != tc.want {
			t.Errorf("%+v: получено %d", tc, got)
		}
	}
}

// TestZIPReadAhead проверяет ограничения по памяти, числу работников и типу носителя.
func TestZIPReadAhead(t *testing.T) {
	oldMemory, oldStorage := availableMemory, storageLimit
	t.Cleanup(func() { availableMemory, storageLimit = oldMemory, oldStorage })
	for _, tc := range []struct{ workers, freeMiB, disk, want int }{
		{8, 0, 16, 0}, {4, 511, 16, 0}, {2, 4096, 16, 0}, {3, 4096, 16, 1},
		{4, 512, 16, 2}, {8, 8192, 2, 1}, {8, 8192, 8, 1},
	} {
		availableMemory = func() uint64 { return uint64(tc.freeMiB) << 20 }
		storageLimit = func(string) int { return tc.disk }
		if got := ZIPReadAhead("test", tc.workers); got != tc.want {
			t.Errorf("%+v: глубина %d", tc, got)
		}
	}
}

// TestZIPOpenWorkers проверяет ограничения параллельного открытия файлов.
func TestZIPOpenWorkers(t *testing.T) {
	oldMemory, oldStorage := availableMemory, storageLimit
	t.Cleanup(func() { availableMemory, storageLimit = oldMemory, oldStorage })
	for _, tc := range []struct{ workers, freeMiB, disk, want int }{
		{8, 0, 16, 8}, {8, 1023, 16, 8}, {8, 1024, 8, 24}, {8, 4096, 2, 8},
		{2, 8192, 16, 2}, {4, 4096, 8, 12}, {12, 8192, 16, 24},
	} {
		availableMemory = func() uint64 { return uint64(tc.freeMiB) << 20 }
		storageLimit = func(string) int { return tc.disk }
		if tc.disk < usbLimit || tc.freeMiB < 1024 || tc.workers < 4 {
			if got := ZIPOpenWorkers("test", tc.workers, true); got != tc.workers {
				t.Errorf("%+v: расширение при ограничениях %d", tc, got)
			}
		}
		if got := ZIPOpenWorkers("test", tc.workers, false); got != tc.want {
			t.Errorf("%+v: предел %d", tc, got)
		}
	}
}

// TestZIPStalledLimit проверяет, что длительное ожидание не перегружает слабые ПК.
func TestZIPStalledLimit(t *testing.T) {
	for _, tc := range []struct{ workers, cpus, freeMiB, want int }{
		{8, 16, 4096, 32}, {8, 15, 4096, 24}, {8, 16, 4095, 24}, {4, 16, 8192, 12}, {12, 24, 8192, 32},
	} {
		if got := zipOpenLimit(tc.workers, tc.cpus, uint64(tc.freeMiB)<<20, true); got != tc.want {
			t.Errorf("%+v: предел %d", tc, got)
		}
	}
}

// TestTarWriters проверяет автоматический выбор числа писателей на разных томах.
func TestTarWriters(t *testing.T) {
	previousCPU := runtime.GOMAXPROCS(2)
	previousStorage, previousMemory := storageLimit, availableMemory
	t.Cleanup(func() {
		runtime.GOMAXPROCS(previousCPU)
		storageLimit, availableMemory = previousStorage, previousMemory
	})
	for _, tc := range []struct{ cpus, volume, freeMiB, want int }{
		{1, 8, 1024, 4}, {2, 8, 1024, 8}, {24, 16, 8192, 8}, {24, 2, 4096, 2}, {2, 8, 256, 2}, {2, 8, 32, 1},
	} {
		runtime.GOMAXPROCS(tc.cpus)
		storageLimit = func(string) int { return tc.volume }
		availableMemory = func() uint64 { return uint64(tc.freeMiB) << 20 }
		if got := TarWriters("."); got != tc.want {
			t.Errorf("%+v, получено %d", tc, got)
		}
	}
}

// TestZIPWriteCeiling проверяет пределы памяти, USB, HDD и двухъядерных CPU.
func TestZIPWriteCeiling(t *testing.T) {
	previousCPU := runtime.GOMAXPROCS(0)
	oldMemory, oldStorage := availableMemory, storageLimit
	t.Cleanup(func() { runtime.GOMAXPROCS(previousCPU); availableMemory, storageLimit = oldMemory, oldStorage })
	for _, tc := range []struct{ cpus, disk, mib, want int }{
		{24, 16, 8192, 24}, {24, 8, 8192, 16}, {24, 2, 8192, 2}, {2, 2, 8192, 2}, {2, 8, 512, 4}, {2, 16, 8192, 2}, {2, 8, 511, 2}, {1, 16, 8192, 1}, {24, 8, 1024, 8}, {24, 8, 0, 8},
	} {
		runtime.GOMAXPROCS(tc.cpus)
		availableMemory = func() uint64 { return uint64(tc.mib) << 20 }
		storageLimit = func(string) int { return tc.disk }
		initial := extractionLimit(tc.cpus, availableMemory(), tc.disk)
		if got := ZIPWriteCeiling(".", initial); got != tc.want {
			t.Errorf("%+v: получено %d", tc, got)
		}
	}
}
