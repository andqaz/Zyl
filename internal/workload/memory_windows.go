// Запрашивает доступную физическую память перед операцией ZIP.
// При отказе Windows планирование продолжается по числу процессоров.
package workload

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

func init() {
	status := windows.NewLazySystemDLL("kernel32.dll").NewProc("GlobalMemoryStatusEx")
	availableMemory = func() uint64 {
		// MEMORYSTATUSEX содержит два DWORD и семь 64-битных счётчиков.
		var memory struct {
			length, load     uint32
			total, available uint64
			remaining        [5]uint64
		}
		memory.length = uint32(unsafe.Sizeof(memory))
		ok, _, _ := status.Call(uintptr(unsafe.Pointer(&memory)))
		if ok == 0 {
			return 0
		}
		return max(1, memory.available)
	}
}
