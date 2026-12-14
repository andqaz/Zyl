// Восстанавливает полную историю solid RAR при дальней ссылке декодера.
// Повторно читает только префикс архива без изменения очереди записи.
package unpack

import (
	"context"
	"fmt"
	rar "github.com/nwaples/rardecode/v2"
	"io"
)

// replaySolid перечитывает префикс без записи на диск. Перед повтором
// сверяет текущий заголовок и передаёт владение открытым читателем вызывающему.
func replaySolid(ctx context.Context, path string, ordinal int, want *rar.FileHeader) (*rar.ReadCloser, error) {
	full, err := OpenConversionRAR(path, false)
	if err != nil {
		return nil, err
	}
	for i := 0; i <= ordinal; i++ {
		if err = ctx.Err(); err != nil {
			break
		}
		var h *rar.FileHeader
		h, err = full.Next()
		if err != nil {
			break
		}
		if rarNeedsNative(h) {
			err = ErrNative
			break
		}
		if i == ordinal {
			if h.Name != want.Name || h.UnPackedSize != want.UnPackedSize || h.IsDir || !h.ModificationTime.Equal(want.ModificationTime) {
				err = fmt.Errorf("архив изменился при чтении: %s", path)
				break
			}
			return full, nil
		}
		if !h.IsDir {
			if _, err = full.WriteTo(io.Discard); err != nil {
				break
			}
		}
	}
	full.Close()
	return nil, err
}
