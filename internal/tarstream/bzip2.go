// Подключает нативный BZip2 к писателю TAR. Оба формата обрабатываются
// потоком, поэтому промежуточный TAR на диске не требуется.
package tarstream

import (
	"fmt"
	"io"
	"zyl/internal/sevenzip"
)

func newBzip2Writer(out io.Writer, workers, level int) (io.WriteCloser, error) {
	if level != 1 && level != 5 && level != 9 {
		return nil, fmt.Errorf("неподдерживаемый уровень BZip2: %d", level)
	}
	engine, err := sevenzip.FullEngine()
	if err != nil {
		return nil, err
	}
	args := []string{"a", "-tbzip2", "-si", "-so", "-an", fmt.Sprintf("-mx=%d", level)}
	if level == 1 {
		// Большой блок сохраняет совпадения между соседними записями TAR.
		// До четырёх кодировщиков ограничивают число таких блоков в памяти.
		args = append(args, "-md=900000b")
		if workers == 0 || workers > 4 {
			workers = 4
		}
	}
	return startCodecWriter(engine, out, append(args, sevenzip.ThreadOption(workers)))
}
