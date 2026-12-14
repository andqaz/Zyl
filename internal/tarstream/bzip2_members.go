// Подбирает порядок соседних обычных файлов для быстрого профиля TAR.BZ2.
// Планировщик хранит только заголовки. Предварительное чтение использует общий конвейер TAR.
package tarstream

import (
	"archive/tar"
	"path/filepath"
)

const (
	bzip2BatchSize = 64
	// Нулевые поля заголовка и выравнивание TAR сильно сокращаются первым этапом RLE.
	// Точный остаток зависит от данных и не требует отдельного прохода по файлу.
	estimatedHeaderBytes = 80
	bzipBlockBytes       = 300000
	estimatedBlockBytes  = bzipBlockBytes - 20
)

type bzip2Batch struct {
	visit   func(*member) error
	offset  int64
	pending []*member
}

func writeBzip2Members(tw *tar.Writer, source string, workers int, progress *byteProgress) error {
	if workers <= 0 || workers > 4 {
		workers = 4
	}
	// Для коротких файлов перекрываем открытие и чтение; большие передаются потоком.
	return writeMemberStream(tw, source, workers, progress, nil, walkBzip2Members, packReadAheadLimit)
}

func walkBzip2Members(source string, visit func(*member) error) error {
	batch := bzip2Batch{visit: visit, pending: make([]*member, 0, bzip2BatchSize)}
	err := walkMembers(source, func(m *member) error {
		if m.header.Typeflag != tar.TypeReg {
			if err := batch.flush(); err != nil {
				return err
			}
			return batch.emit(m)
		}
		if len(batch.pending) > 0 && filepath.Dir(batch.pending[0].path) != filepath.Dir(m.path) {
			if err := batch.flush(); err != nil {
				return err
			}
		}
		batch.pending = append(batch.pending, m)
		if len(batch.pending) == bzip2BatchSize {
			return batch.flush()
		}
		return nil
	})
	if err != nil {
		return err
	}
	return batch.flush()
}

func (b *bzip2Batch) flush() error {
	for len(b.pending) > 0 {
		free := int64(estimatedBlockBytes) - b.offset
		// Сохраняем порядок обхода среди подходящих записей. Поиск самого
		// большого файла удлиняет сортировку повторяющихся блоков внутри BZip2.
		best := 0
		for i, m := range b.pending {
			if m.header.Size <= free-estimatedHeaderBytes {
				best = i
				break
			}
		}
		m := b.pending[best]
		copy(b.pending[best:], b.pending[best+1:])
		last := len(b.pending) - 1
		b.pending[last] = nil
		b.pending = b.pending[:last]
		if err := b.emit(m); err != nil {
			return err
		}
	}
	return nil
}

func (b *bzip2Batch) emit(m *member) error {
	b.offset = (b.offset + m.header.Size%estimatedBlockBytes + estimatedHeaderBytes) % estimatedBlockBytes
	return b.visit(m)
}
