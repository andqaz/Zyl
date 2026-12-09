// Соединяет поток TAR с нативным кодеком XZ или BZip2. Ошибка контрольной суммы может
// прийти после последнего блока данных, поэтому EOF подтверждается кодом выхода.
package tarstream

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"os/exec"

	"zyl/internal/sevenzip"
)

const codecPipeBufferSize = 128 << 10

type codecProcessWriter struct {
	*bufio.Writer
	pipe io.WriteCloser
	cmd  *exec.Cmd
}

func startCodecWriter(engine string, out io.Writer, args []string) (io.WriteCloser, error) {
	cmd := exec.Command(engine, args...)
	cmd.Stdout = out
	child, stdin, err := codecPipe()
	if err != nil {
		return nil, err
	}
	cmd.Stdin = child
	defer child.Close()
	if err = cmd.Start(); err != nil {
		stdin.Close()
		return nil, err
	}
	return &codecProcessWriter{bufio.NewWriterSize(stdin, codecPipeBufferSize), stdin, cmd}, nil
}

func (w *codecProcessWriter) Close() error {
	return errors.Join(w.Flush(), w.pipe.Close(), w.cmd.Wait())
}

type codecProcessReader struct {
	reader *bufio.Reader
	pipe   io.ReadCloser
	cmd    *exec.Cmd
	end    error
}

func startCodecReader(engine string, input io.Reader, codec string, workers int) (io.ReadCloser, error) {
	cmd := exec.Command(engine, "x", "-t"+codec, "-si", "-so", "-an", sevenzip.ThreadOption(workers))
	cmd.Stdin = input
	stdout, child, err := codecPipe()
	if err != nil {
		return nil, err
	}
	cmd.Stdout = child
	defer child.Close()
	if err = cmd.Start(); err != nil {
		stdout.Close()
		return nil, err
	}
	return &codecProcessReader{reader: bufio.NewReaderSize(stdout, codecPipeBufferSize), pipe: stdout, cmd: cmd}, nil
}

func (r *codecProcessReader) Read(p []byte) (int, error) {
	if r.end != nil {
		return 0, r.end
	}
	n, err := r.reader.Read(p)
	if err == io.EOF {
		_ = r.pipe.Close()
		r.end = io.EOF
		if status := r.cmd.Wait(); status != nil {
			r.end = fmt.Errorf("декодирование потока TAR: %w", status)
		}
		err = r.end
	}
	return n, err
}

func (r *codecProcessReader) Close() error {
	if r.end != nil {
		return nil
	}
	// Потребитель прекратил разбор TAR до конца файла. Освобождаем канал
	// и дожидаемся завершения декодера перед удалением рабочего каталога.
	err := r.pipe.Close()
	_ = r.cmd.Process.Kill()
	_ = r.cmd.Wait()
	r.end = io.ErrClosedPipe
	return err
}
