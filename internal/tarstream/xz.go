// Настраивает потоковый кодировщик XZ для общего писателя TAR.
// Профиль определяет объём истории LZMA2 и стоимость поиска повторов.
package tarstream

import (
	"fmt"
	"io"
	"zyl/internal/sevenzip"
	"zyl/internal/workload"

	"github.com/ulikunitz/xz"
	"github.com/ulikunitz/xz/lzma"
)

func newXZWriter(out io.Writer, workers, level int) (io.WriteCloser, error) {
	var config xz.WriterConfig
	switch level {
	case 1:
		config.DictCap = 1 << 20
	case 5:
		config.DictCap = 8 << 20
	case 9:
		config.DictCap = 32 << 20
		config.Matcher = lzma.BinaryTree
	default:
		return nil, fmt.Errorf("неподдерживаемый уровень сжатия XZ: %d", level)
	}
	if engine, err := sevenzip.Encoder(); err == nil {
		return startXZWriter(engine, out, workers, level)
	}
	return config.NewWriter(out)
}

func startXZWriter(engine string, out io.Writer, workers, level int) (io.WriteCloser, error) {
	args := []string{"a", "-txz", "-si", "-so", "-an", fmt.Sprintf("-mx=%d", level), "-mcrc=8"}
	if level == 1 {
		workers = workload.BlockWorkers(workers)
		if workers > 4 {
			args = append(args, "-ms=512k", "-m0=LZMA2:d=512k:fb=32:mf=hc4:a=0")
		} else {
			args = append(args, "-ms=8m", "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0:mc=1")
		}
	}
	return startCodecWriter(engine, out, append(args, sevenzip.ThreadOption(workers)))
}

func startXZReader(engine string, input io.Reader, workers int) (io.ReadCloser, error) {
	// Каждый параллельно декодируемый блок удерживает вход и выход до передачи TAR.
	if workers < 1 || workers > 4 {
		workers = 4
	}
	return startCodecReader(engine, input, "xz", workers)
}
