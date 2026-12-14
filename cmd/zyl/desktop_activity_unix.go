//go:build linux || darwin

// Рабочие процессы держат разделяемые блокировки текущей версии и загрузки.
// Агент проверяет активность между порциями данных, не задерживая архиватор.
package main

import (
	"errors"
	"io"
	"os"
	"path/filepath"
	"syscall"
	"time"
)

func init() { operationLease = leaseUnixOperation }

func leaseUnixOperation(args []string) func() {
	if len(args) == 0 || args[0] == "--version" || (len(args) > 1 && args[0] == "desktop-job" &&
		(args[1] == "background-update" || args[1] == "install-mac" || args[1] == "fetch-release")) {
		return nil
	}
	cache, err := os.UserCacheDir()
	if err != nil {
		return nil
	}
	dir := filepath.Join(cache, "zyl-updates")
	if os.MkdirAll(dir, 0700) != nil {
		return nil
	}
	var held []*os.File
	for _, name := range []string{"activity", "work"} {
		f, e := os.OpenFile(filepath.Join(dir, name), os.O_CREATE|os.O_RDWR, 0600)
		if e == nil {
			if syscall.Flock(int(f.Fd()), syscall.LOCK_SH) == nil {
				held = append(held, f)
			} else {
				f.Close()
			}
		}
	}
	return func() {
		for _, f := range held {
			f.Close()
		}
	}
}

type idleReader struct {
	io.Reader
	lock *os.File
}

func (r idleReader) Read(p []byte) (int, error) {
	for {
		err := syscall.Flock(int(r.lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB)
		if err == nil {
			// Освобождаем блокировку перед сетевым чтением: новая упаковка
			// не должна ждать ответа сервера или чтения всего буфера.
			if err = syscall.Flock(int(r.lock.Fd()), syscall.LOCK_UN); err != nil {
				return 0, err
			}
			return r.Reader.Read(p)
		}
		if !errors.Is(err, syscall.EWOULDBLOCK) {
			return 0, err
		}
		time.Sleep(250 * time.Millisecond)
	}
}
