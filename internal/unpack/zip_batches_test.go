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

// TestZIPBatchStorage проверяет переходы между блоками при разной длине
// групп и изоляцию соседних срезов при возможном добавлении элементов.
func TestZIPBatchStorage(t *testing.T) {
	var c catalog
	var batches zipBatches
	const count = 4101
	for i := range count {
		name := "a/file"
		if i%97 == 0 {
			name = "b/file"
		}
		batches.add(&c, entry{name: name, order: i})
	}
	n := 0
	for _, g := range c.groups {
		if len(g) == 0 || len(g) > 128 || cap(g) != len(g) {
			t.Fatalf("неверные границы группы %d/%d", len(g), cap(g))
		}
		for _, e := range g {
			if e.order != n || e.name != g[0].name {
				t.Fatalf("ошибка порядка или папки на записи %d", n)
			}
			n++
		}
	}
	if n != count {
		t.Fatalf("получено %d записей", n)
	}
}

// BenchmarkZIPBatches измеряет выделения при планировании 100 тысяч
// мелких файлов отдельно от чтения архива и записи на диск.
func BenchmarkZIPBatches(b *testing.B) {
	b.ReportAllocs()
	for b.Loop() {
		var c catalog
		var batches zipBatches
		for i := range 100000 {
			batches.add(&c, entry{name: "document.bin", size: 1024, order: i})
		}
		if len(c.groups) != 782 {
			b.Fatal(len(c.groups))
		}
	}
}
