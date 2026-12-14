// Проверяет подбор числа писателей ZIP без изменения параметров диска.
// Для проверки очереди заменяем только исполнителя групп и считаем выданные записи.
package unpack

import (
	"errors"
	"testing"
	"time"
)

// TestZIPWriteChoice проверяет быстрый и медленный носитель и пограничные замеры.
func TestZIPWriteChoice(t *testing.T) {
	if zipTrial(16, time.Millisecond) != 16 || zipTrial(16, 5*time.Millisecond) != 2 {
		t.Fatal("неверный выбор пробного пула")
	}
	for _, tc := range []struct{ trial, elapsed, want int }{
		{16, 80, 16}, {16, 99, 8}, {16, 110, 8}, {2, 100, 2}, {2, 120, 8}, {16, 0, 8},
	} {
		if n := zipWinner(8, tc.trial, 100*time.Millisecond, time.Duration(tc.elapsed)*time.Millisecond); n != tc.want {
			t.Errorf("%+v: получено %d", tc, n)
		}
	}
}

// TestZIPAdaptiveCoverage проверяет порядок, ограничение памяти и остановку при ошибке.
func TestZIPAdaptiveCoverage(t *testing.T) {
	groups := make([][]entry, 96)
	for i := range groups {
		groups[i] = make([]entry, 100)
		groups[i][0].order = i
	}
	for _, config := range []struct{ workers, ceiling int }{{2, 2}, {8, 8}, {8, 16}, {2, 4}} {
		workers := config.workers
		seen := 0
		err := adaptiveZIP(groups, workers, config.ceiling, func(part [][]entry, n int) error {
			if n < 1 || n > config.ceiling {
				t.Fatalf("лимит %d", n)
			}
			for _, g := range part {
				if g[0].order != seen {
					t.Fatal("повтор или пропуск группы")
				}
				seen++
			}
			return nil
		})
		if err != nil || seen != len(groups) {
			t.Fatalf("%v, групп %d", err, seen)
		}
	}
	failed := errors.New("ошибка записи")
	calls := 0
	err := adaptiveZIP(groups, 8, 16, func(_ [][]entry, _ int) error { calls++; return failed })
	if !errors.Is(err, failed) || calls != 1 {
		t.Fatalf("%v, запусков %d", err, calls)
	}
	calls = 0
	err = adaptiveZIP(groups, 8, 16, func(_ [][]entry, _ int) error {
		calls++
		if calls == 2 {
			return failed
		}
		return nil
	})
	if !errors.Is(err, failed) || calls != 2 {
		t.Fatalf("ошибка второй группы: %v, запусков %d", err, calls)
	}
	groups[0][0].size = 64 << 20
	if n, _ := zipSample(groups, 8); n != 0 {
		t.Fatal("неоднородная проба")
	}
}
