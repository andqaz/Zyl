//go:build !windows && ((!darwin && !linux) || !cgo || !zyl_native)

// Использует переносимый кодировщик Deflate на платформах без нативного модуля Zyl.
package fastzip

func nativeAvailable() bool { return false }

func nativeEncode([]byte, int, bool) []byte { return nil }

func nativeEncodeInto([]byte, int, bool, []byte) []byte { return nil }
