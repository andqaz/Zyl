//go:build windows && cgo && zyl_wincab

// Точка входа CLI для загрузки из нативного zyl.exe. Windows передаёт обоим
// модулям одну командную строку, стандартные дескрипторы и контекст отмены.
package main

import "C"
import (
	"fmt"
	"os"
)

//export ZylRunCommand
func ZylRunCommand() C.int {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		return 1
	}
	return 0
}
