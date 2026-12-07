// Создание обновлённой версии архива в каталоге назначения без промежуточного клонирования оригинала.
package main

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"zyl/internal/fastzip"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
)

func addCommand(args []string) error {
	flags := flag.NewFlagSet("add", flag.ContinueOnError)
	workers := flags.Int("j", 0, "лимит работников")
	password := flags.Bool("password", false, "шифровать добавляемые данные 7z и заголовок")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 3 || *workers < 0 || *workers > 8 {
		return fmt.Errorf("zyl add [-j 1..8] [-password] АРХИВ КАТАЛОГ НОВЫЙ_АРХИВ")
	}
	source, err := filepath.Abs(flags.Arg(0))
	if err != nil {
		return err
	}
	dir, err := filepath.Abs(flags.Arg(1))
	if err != nil {
		return err
	}
	dir, err = filepath.EvalSymlinks(dir)
	if err != nil {
		return err
	}
	info, err := os.Stat(dir)
	if err != nil {
		return err
	}
	if !info.IsDir() {
		return fmt.Errorf("укажите каталог добавляемых файлов")
	}
	target, err := filepath.Abs(flags.Arg(2))
	if err != nil {
		return err
	}
	parent, err := filepath.EvalSymlinks(filepath.Dir(target))
	if err != nil {
		return err
	}
	target = filepath.Join(parent, filepath.Base(target))
	if rel, err := filepath.Rel(dir, target); err == nil && filepath.IsLocal(rel) {
		return fmt.Errorf("назначение должно быть вне добавляемого каталога")
	}
	format := strings.ToLower(filepath.Ext(source))
	if format != strings.ToLower(filepath.Ext(target)) || (format != ".zip" && format != ".7z") {
		return fmt.Errorf("форматы исходного и нового архива должны совпадать")
	}
	if _, err := os.Lstat(target); err == nil {
		return fmt.Errorf("назначение уже существует")
	} else if !os.IsNotExist(err) {
		return err
	}
	stage, err := os.MkdirTemp(parent, ".zyl-add-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	temp := filepath.Join(stage, "archive"+format)
	if format == ".7z" {
		err = sevenzip.Add7z(dir, source, temp, *password, *workers)
	} else {
		if *password {
			return fmt.Errorf("-password доступен для добавления в 7z")
		}
		var f *os.File
		f, err = os.Create(temp)
		if err != nil {
			return err
		}
		err = fastzip.Add(source, dir, f, *workers)
		closeErr := f.Close()
		if err == nil {
			err = closeErr
		}
	}
	if err != nil {
		return err
	}
	return publish.Move(temp, target)
}
