// Проверяет выбор профиля 7z без искусственного расходования памяти машины.
package workload

import "testing"

// TestLZMA2Budget проверяет границы словаря, параллелизм и ручной режим.
func TestLZMA2Budget(t *testing.T) {
	for _, tc := range []struct{ level, cpus, freeMiB, threads, dict int }{
		{9, 16, 0, 8, 0},
		{9, 1, 12, 1, 1},
		{9, 4, 512, 2, 16},
		{9, 8, 2048, 2, 64},
		{9, 8, 8191, 2, 128},
		{9, 8, 8192, 2, 0},
		{9, 8, 16384, 4, 0},
		{9, 32, 32768, 8, 0},
		{9, 24, 49152, 12, 0},
		{9, 24, 65536, 16, 0},
		{5, 24, 16383, 8, 0},
		{5, 24, 16384, 16, 0},
		{5, 12, 32768, 8, 0},
		{5, 4, 512, 2, 16},
		{5, 4, 1024, 2, 0},
		{5, 2, 4096, 2, 0},
	} {
		n, d := lzma2Budget(tc.level, tc.cpus, uint64(tc.freeMiB)<<20)
		if n != tc.threads || d != tc.dict {
			t.Errorf("%+v: got %d threads, %d MiB", tc, n, d)
		}
	}
	if n, d := LZMA2Budget(9, 6); n != 6 || d != 0 {
		t.Errorf("manual: %d threads, %d MiB", n, d)
	}
}

// TestBlockWorkers проверяет резерв памяти, ограничение CPU и ручной выбор.
func TestBlockWorkers(t *testing.T) {
	for _, tc := range []struct{ cpus, freeMiB, want int }{
		{1, 8192, 1}, {2, 0, 2}, {24, 0, 4}, {8, 100, 1},
		{12, 511, 3}, {24, 3072, 24}, {64, 32768, 24},
	} {
		if got := blockWorkers(tc.cpus, uint64(tc.freeMiB)<<20); got != tc.want {
			t.Errorf("blockWorkers(%d, %d MiB) = %d, want %d", tc.cpus, tc.freeMiB, got, tc.want)
		}
	}
	if got := BlockWorkers(3); got != 3 {
		t.Fatalf("manual override: got %d", got)
	}
}
