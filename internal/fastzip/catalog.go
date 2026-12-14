// Ограничивает память каталога нового ZIP. Порции archive/zip имеют общие
// смещения, их каталоги временно хранятся отдельно до завершения упаковки.
package fastzip

import (
	"archive/zip"
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
)

const catalogBatch = 8192
const catalogNameBudget = 1 << 20

// catalogWriter хранит только текущую порцию заголовков. Доступ к ней
// и переключение потока принадлежат одному последовательному писателю.
type catalogWriter struct {
	*zip.Writer
	output        io.Writer
	offset        int64
	batch, names  int
	records       uint64
	spool         *os.File
	spoolName     string
	tail          bytes.Buffer
	capture, wide bool
	compressor    zip.Compressor
	history       *archiveHistory
}

type catalogOutput struct{ c *catalogWriter }

// Write направляет байты в архив либо в буфер завершения текущей порции.
func (o catalogOutput) Write(p []byte) (int, error) {
	c := o.c
	if c.capture {
		return c.tail.Write(p)
	}
	n, err := c.output.Write(p)
	c.offset += int64(n)
	if n != len(p) && err == nil {
		err = io.ErrShortWrite
	}
	return n, err
}

func newCatalogWriter(out io.Writer) *catalogWriter {
	c := &catalogWriter{output: out}
	c.Writer = zip.NewWriter(catalogOutput{c})
	file, _ := out.(*os.File)
	c.history = newHistory(file, c.Writer)
	return c
}

// next вызывается только последовательным писателем перед созданием записи.
// При редактировании существующего ZIP сохраняем исходный писатель с комментарием.
func (c *catalogWriter) next(h *zip.FileHeader) error {
	if c.output == nil {
		return nil
	}
	if c.batch >= catalogBatch || c.names >= catalogNameBudget {
		if c.spool == nil {
			f, err := os.CreateTemp("", "zyl-directory-*.tmp")
			if err != nil {
				return err
			}
			c.spool = f
			c.spoolName = filepath.Base(f.Name())
		}
		if err := c.spill(); err != nil {
			return err
		}
		c.Writer = zip.NewWriter(catalogOutput{c})
		c.Writer.SetOffset(c.offset)
		if c.compressor != nil {
			c.RegisterCompressor(zip.Deflate, c.compressor)
		}
		if c.history != nil {
			c.history.writer = c.Writer
		}
		c.batch, c.names = 0, 0
	}
	c.batch++
	c.records++
	c.names += len(h.Name) + len(h.Comment) + len(h.Extra)
	return nil
}

// Close стандартного писателя сначала завершает последнюю потоковую запись.
// Её остаток возвращаем в архив, а в отдельный файл попадает только каталог.
func (c *catalogWriter) spill() error {
	if err := c.Flush(); err != nil {
		return err
	}
	c.tail.Reset()
	c.capture = true
	if c.history != nil {
		c.history.writer = nil
	}
	if err := c.Writer.Close(); err != nil {
		return err
	}
	c.capture = false
	prefix, dir, wide, err := splitCatalog(c.tail.Bytes(), uint64(c.offset))
	if err != nil {
		return err
	}
	c.wide = c.wide || wide
	if len(prefix) > 0 {
		if _, err = (catalogOutput{c}).Write(prefix); err != nil {
			return err
		}
	}
	_, err = c.spool.Write(dir)
	return err
}

func (c *catalogWriter) finish() error {
	if c.spool == nil {
		return c.Writer.Close()
	}
	if err := c.spill(); err != nil {
		return err
	}
	if _, err := c.spool.Seek(0, io.SeekStart); err != nil {
		return err
	}
	size, err := io.Copy(c.output, c.spool)
	if err != nil {
		return err
	}
	end := catalogEnd(c.records, uint64(size), uint64(c.offset), c.wide)
	_, err = (catalogOutput{c}).Write(end)
	return err
}

func (c *catalogWriter) cleanup() error {
	if c.spool == nil {
		return nil
	}
	return errors.Join(c.spool.Close(), os.Remove(c.spool.Name()))
}
