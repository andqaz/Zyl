// Проверяет границы задач для распаковки и сохранение исходного порядка записей.
package unpack

import "testing"

func TestZIPBatches(t *testing.T) {
	var c catalog
	var batches zipBatches
	for range 129 {
		batches.add(&c, entry{name: "a/file", size: 1})
	}
	batches.add(&c, entry{name: "a/large", size: ^uint64(0)})
	batches.add(&c, entry{name: "a/next", size: 1})
	batches.add(&c, entry{name: "b/next", size: 1})
	want := []int{128, 1, 1, 1, 1}
	if len(c.groups) != len(want) {
		t.Fatalf("groups=%d", len(c.groups))
	}
	for i, n := range want {
		if len(c.groups[i]) != n {
			t.Fatalf("group %d: got %d, want %d", i, len(c.groups[i]), n)
		}
	}
	if c.groups[2][0].name != "a/large" || c.groups[4][0].name != "b/next" {
		t.Fatal("entry order changed")
	}
}
