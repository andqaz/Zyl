// На Unix размер буфера канала выбирает ядро.
//go:build !windows

package unpack

import "os"

func decoderPipe() (*os.File, *os.File, error) { return os.Pipe() }
