// Передаёт результат единственной записи 7z прямо в уже открытый файл.
// Выбор имени и создание назначения остаются у Zyl, CRC проверяет декодер.
package unpack

import (
	"context"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"time"
)

func decodeSingleFile(ctx context.Context, engine, archive string, root *os.Root, e entry, threads int) (err error) {
	name, err := localName(e.name)
	if err != nil {
		return err
	}
	if err = root.MkdirAll(filepath.Dir(name), 0755); err != nil {
		return err
	}
	file, err := root.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return err
	}
	defer func() {
		if closeErr := file.Close(); err == nil {
			err = closeErr
		}
	}()

	cmd := exec.CommandContext(ctx, engine, "x", "-so", "-bso0", "-bsp0", "-spd", "-ssc", "-mmt="+strconv.Itoa(threads), "--", archive, e.name)
	cmd.Stdout, cmd.Stderr = file, os.Stderr
	if err = cmd.Start(); err != nil {
		return err
	}
	var reported int64
	if err = waitFileDecode(cmd, file, e, &reported); err != nil {
		return err
	}
	st, err := file.Stat()
	if err != nil {
		return err
	}
	if uint64(st.Size()) != e.size {
		return fmt.Errorf("%s: не совпадает размер", name)
	}
	if err = restoreFileInfo(root, name, file, e); err != nil {
		return err
	}
	reportFileBytes(e.progress, &reported, st.Size())
	return nil
}

// Размер открытого файла отражает количество уже записанных байтов.
// Последний процент отправляет вызывающий код после проверки результата.
func waitFileDecode(cmd *exec.Cmd, file *os.File, e entry, reported *int64) error {
	if e.progress == nil {
		return cmd.Wait()
	}
	finished := make(chan error, 1)
	go func() { finished <- cmd.Wait() }()
	ticker := time.NewTicker(100 * time.Millisecond)
	defer ticker.Stop()
	for {
		select {
		case err := <-finished:
			return err
		case <-ticker.C:
			if info, err := file.Stat(); err == nil {
				reportFileBytes(e.progress, reported, min(info.Size(), int64(e.size)-1))
			}
		}
	}
}

func reportFileBytes(notify func(int), reported *int64, size int64) {
	for notify != nil && size > *reported {
		n := min(size-*reported, 1<<30)
		notify(int(n))
		*reported += n
	}
}
