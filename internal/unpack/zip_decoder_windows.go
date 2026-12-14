// Подключает нативный декодер крупных записей под штатной проверкой CRC и
// дескриптора archive/zip. На время жизни каждого буфера резервируется место.
package unpack

import (
	"archive/zip"
	"io"
)

type sectionSizes struct{ packed, plain int }
type reservedReader struct {
	io.ReadCloser
	slots chan struct{}
}

func (r *reservedReader) Close() error {
	err := r.ReadCloser.Close()
	if r.slots != nil {
		<-r.slots
		r.slots = nil
	}
	return err
}

type inflateError struct{ err error }

func (r inflateError) Read([]byte) (int, error) { return 0, r.err }
func (r inflateError) Close() error             { return nil }

func (p *zipBuffers) zipDecoder(files []*zip.File, fallback zip.Decompressor) zip.Decompressor {
	api := inflater()
	if api == nil {
		return fallback
	}
	sizes := make(map[int64]sectionSizes)
	for _, f := range files {
		if f.Method != zip.Deflate || f.Flags&1 != 0 || f.UncompressedSize64 < 32<<10 ||
			f.UncompressedSize64 > 64<<20 || f.CompressedSize64 == 0 || f.CompressedSize64 > 32<<20 {
			continue
		}
		if f.Flags&8 == 0 && f.UncompressedSize64 <= 8<<20 && f.CompressedSize64 <= 8<<20 {
			continue
		}
		if offset, err := f.DataOffset(); err == nil {
			// Одинаковые смещения могут означать несколько описаний одного потока.
			if _, duplicate := sizes[offset]; duplicate {
				sizes[offset] = sectionSizes{}
				continue
			}
			sizes[offset] = sectionSizes{int(f.CompressedSize64), int(f.UncompressedSize64)}
		}
	}
	if len(sizes) == 0 {
		return fallback
	}
	slots := make(chan struct{}, 2)
	return func(input io.Reader) io.ReadCloser {
		section, ok := input.(*io.SectionReader)
		if !ok {
			return fallback(input)
		}
		_, offset, length := section.Outer()
		size := sizes[offset]
		if size.plain == 0 || int64(size.packed) != length {
			return fallback(input)
		}
		select {
		case slots <- struct{}{}:
		default:
			return fallback(input)
		}
		reader, err := api.inflate(p, input, size.packed, size.plain, func() (io.ReadCloser, error) { return fallback(input), nil })
		if err != nil {
			<-slots
			return inflateError{err}
		}
		return &reservedReader{reader, slots}
	}
}
