// Последовательно читает заголовки RAR и восстанавливает времена каталогов после записи файлов.
// Для очереди малых файлов выбирает компактное окно до открытия декодера.
package unpack

import (
	"context"
	"io/fs"
	"os"

	rar "github.com/nwaples/rardecode/v2"
)

func extractRAR(path, dir string, workers int, notify func(int)) error {
	var count func(int)
	compact := false
	if notify != nil || (supportsCompactRAR && workers > 1) {
		total, largest, err := rarSizes(path)
		if err != nil {
			return ErrNative
		}
		// Повтор допустим только пока вся текущая запись помещается в слот.
		// Для короткого блока дешевле сразу читать полную историю.
		compact = supportsCompactRAR && workers > 1 && total >= 8<<20 && largest <= rarMediumBuffer
		if notify != nil {
			count = makeProgress(total, notify)
		}
	}
	root, err := os.OpenRoot(dir)
	if err != nil {
		return err
	}
	defer root.Close()
	err = extractRARStream(context.Background(), path, root, workers, count, compact)
	if err == nil && notify != nil {
		notify(100)
	}
	return err
}

func rarNeedsNative(h *rar.FileHeader) bool {
	return h.Encrypted || h.HeaderEncrypted || h.UnKnownSize || h.UnPackedSize < 0 || h.LinkType != 0 || h.Mode()&fs.ModeSymlink != 0 || h.Version != 0
}

// VisitRAR передаёт заголовки по порядку без распаковки содержимого.
// При ошибке чтения вызывающий код должен отбросить частичный каталог.
func VisitRAR(path string, visit func(*rar.FileHeader), options ...rar.Option) error {
	return visitRAR(path, visit, append(options, rar.BufferSize(128<<10))...)
}

func rarSizes(path string) (uint64, uint64, error) {
	var total, largest uint64
	var overflow bool
	err := VisitRAR(path, func(h *rar.FileHeader) {
		if !h.IsDir && h.UnPackedSize > 0 {
			size := uint64(h.UnPackedSize)
			largest = max(largest, size)
			total += size
			overflow = overflow || total < size
		}
	})
	if overflow {
		return 0, 0, ErrNative
	}
	if err != nil {
		return 0, 0, err
	}
	return total, largest, nil
}
