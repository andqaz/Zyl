//go:build !windows

// Использует переносимый кодировщик Deflate на платформах без нативного модуля Zyl.
package fastzip

func nativeAvailable() bool                 { return false }

func nativeEncode([]byte, int, bool) []byte { return nil }
