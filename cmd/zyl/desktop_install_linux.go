//go:build linux

// В Linux установкой проверенного пакета занимается системный менеджер DEB.
package main

import "fmt"

func installMacUpdate([]string) error { return fmt.Errorf("macOS bundle required") }
