// Package fileprogress передаёт интерфейсу текущий файл из параллельных
// кодеков CLI. Обычный процентный протокол и библиотечные вызовы не меняются.
package fileprogress

import (
	"fmt"
	"os"
	"strings"
	"sync/atomic"
	"time"
)

var enabled atomic.Bool
var next atomic.Int64
var start = time.Now()

// Enable включает отчёты для одной команды CLI до запуска её работников.
func Enable() {
	next.Store(0)
	enabled.Store(true)
}

// Disable прекращает вывод после завершения команды.
func Disable() { enabled.Store(false) }

// Current выбирает одного из активных работников не чаще десяти раз в секунду.
func Current(name string) {
	if !enabled.Load() || name == "" {
		return
	}
	deadline := next.Load()
	now := int64(time.Since(start))
	if now < deadline || !next.CompareAndSwap(deadline, now+int64(100*time.Millisecond)) {
		return
	}
	name = strings.Map(func(c rune) rune {
		if c < ' ' {
			return ' '
		}
		return c
	}, name)
	fmt.Fprintln(os.Stdout, "CURRENT", name)
}

// Enabled сообщает внешнему кодеку, требуется ли вывод имён.
func Enabled() bool { return enabled.Load() }
