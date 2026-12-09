// Последовательно читает заголовки RAR и восстанавливает времена каталогов после записи файлов.
// Список распакованных размеров требуется лишь при отображении побайтового прогресса.
package unpack

import (
	"context"
	"io/fs"
	"os"

	rar "github.com/nwaples/rardecode/v2"
)

func extractRAR(path, dir string, workers int, notify func(int)) error {
	var count func(int)
	if notify != nil {
		files, err := rar.List(path)
		if err != nil {
			return ErrNative
		}
		var total uint64
		for _, f := range files {
			if !f.IsDir && f.UnPackedSize > 0 {
				total += uint64(f.UnPackedSize)
			}
		}
		count = makeProgress(total, notify)
	}
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	err = extractRARStream(context.Background(), path, root, workers, count)
	if err == nil && notify != nil {
		notify(100)
	}
	return err
}

func rarNeedsNative(h *rar.FileHeader) bool {
	return h.Encrypted || h.HeaderEncrypted || h.UnKnownSize || h.UnPackedSize < 0 || h.LinkType != 0 || h.Mode()&fs.ModeSymlink != 0 || h.Version != 0
}
