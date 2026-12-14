// Настраивает стандартный поток LZ4 Frame для писателя TAR. Малый блок
// ограничивает объём буферов, а контрольная сумма охватывает весь TAR.
package tarstream

import (
	"fmt"
	"io"

	"github.com/pierrec/lz4/v4"
)

func newLZ4Writer(out io.Writer, workers, level int) (*lz4.Writer, error) {
	profile := lz4.Fast
	switch level {
	case 1:
		// На быстром уровне TAR читает файлы параллельно, а один кодировщик
		// обходит очередь блоков и не удерживает рабочий буфер на каждый поток.
		workers = 1
	case 5:
		profile = lz4.Level5
	case 9:
		profile = lz4.Level9
	default:
		return nil, fmt.Errorf("неподдерживаемый уровень сжатия LZ4: %d", level)
	}
	if workers < 1 {
		workers = 4
	}
	writer := lz4.NewWriter(out)
	err := writer.Apply(lz4.BlockSizeOption(lz4.Block256Kb), lz4.ChecksumOption(true), lz4.ConcurrencyOption(min(workers, 4)), lz4.CompressionLevelOption(profile))
	if err != nil {
		return nil, err
	}
	return writer, nil
}
