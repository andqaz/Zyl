// Переиспользует подготовленные данные соседних жёстких ссылок при упаковке.
// Каждое имя получает собственный ZIP-заголовок; хранится не более одной записи.
package fastzip

import (
	"archive/zip"
	"os"
	"sync"
)

type hardlinkRun struct {
	previous os.FileInfo
	identity os.FileInfo
	encoded  result
}

func (run *hardlinkRun) match(info os.FileInfo) bool {
	prev := run.previous
	run.previous = info
	// Ограничиваем как удерживаемую память, так и время синхронного чтения.
	const maxLinkSize = 64 << 10
	if prev != nil && info.Mode().IsRegular() && prev.Mode().IsRegular() && info.Size() <= maxLinkSize &&
		info.Size() == prev.Size() && info.ModTime().Equal(prev.ModTime()) && os.SameFile(prev, info) {
		return true
	}
	run.identity = nil
	run.encoded = result{}
	return false
}

func (run *hardlinkRun) prepare(path string, header zip.FileHeader, info os.FileInfo, encoders *sync.Pool, counter *packCounter, cache *contentCache, level int, slots chan struct{}) (*result, error) {
	if run.identity == nil || !os.SameFile(run.identity, info) {
		// Первая пара похожих записей — только подсказка. Идентификатор
		// для повторного использования получаем у реально прочитанного файла.
		f, err := os.Open(path)
		if err != nil {
			return nil, err
		}
		defer f.Close()
		id, err := f.Stat()
		if err != nil {
			return nil, err
		}
		if !stableLinkID(f, id) || !os.SameFile(id, info) || id.Size() != info.Size() || !id.ModTime().Equal(info.ModTime()) {
			return nil, nil
		}
		run.encoded = prepareFile(f, entry{path, header}, encoders, counter, cache, level, slots)
		if run.encoded.err != nil {
			return nil, run.encoded.err
		}
		run.identity = id
	} else {
		counter.advance(info.Size())
	}
	header.Method = run.encoded.header.Method
	header.CRC32 = run.encoded.header.CRC32
	header.CompressedSize64 = run.encoded.header.CompressedSize64
	return &result{header: header, data: run.encoded.data}, nil
}
