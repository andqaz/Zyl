// На Windows размер обычного анонимного канала мал для потока LZMA2.
// Увеличенная очередь уменьшает число переключений между декодером и писателем.
package unpack

import (
	"golang.org/x/sys/windows"
	"os"
)

func decoderPipe() (*os.File, *os.File, error) {
	var r, w windows.Handle
	if err := windows.CreatePipe(&r, &w, nil, 256<<10); err != nil {
		return nil, nil, err
	}
	return os.NewFile(uintptr(r), "decoder-output"), os.NewFile(uintptr(w), "decoder-writer"), nil
}
