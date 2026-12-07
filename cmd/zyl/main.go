// Консольная точка входа Zyl для упаковки и чтения отдельных элементов архива.
package main

import (
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/fastzip"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
)

func main() {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func run(args []string) error {
	if len(args) == 0 {
		return fmt.Errorf("zyl pack [-j N] [-password] ИСТОЧНИК АРХИВ | extract [-j N] [-native] АРХИВ НОВАЯ_ПАПКА | add [-j N] АРХИВ КАТАЛОГ НОВЫЙ_АРХИВ | list [-cp N] АРХИВ | read [-cp N] АРХИВ ФАЙЛ | replace ZIP ЭЛЕМЕНТ ФАЙЛ НОВЫЙ_ZIP")
	}
	if args[0] == "extract" {
		return extractCommand(args[1:])
	}
	if args[0] == "catalog" && len(args) == 2 {
		return writeCatalog(args[1])
	}
	if args[0] == "add" {
		return addCommand(args[1:])
	}
	if args[0] == "replace" {
		if len(args) != 5 {
			return fmt.Errorf("zyl replace ZIP ЭЛЕМЕНТ ФАЙЛ НОВЫЙ_ZIP")
		}
		f, err := os.CreateTemp(filepath.Dir(args[4]), ".zyl-replace-*")
		if err != nil {
			return err
		}
		defer os.Remove(f.Name())
		err = fastzip.Replace(args[1], args[2], args[3], f)
		closeErr := f.Close()
		if err != nil {
			return err
		}
		if closeErr != nil {
			return closeErr
		}
		return publish.Move(f.Name(), args[4])
	}
	flags := flag.NewFlagSet(args[0], flag.ContinueOnError)
	if args[0] == "pack" {
		// Процесс ожидает присоединения к Windows Job до создания файлов и запуска кодировщика.
		if os.Getenv("ZYL_WAIT_FOR_OWNER") == "1" {
			var ready [1]byte
			if _, err := io.ReadFull(os.Stdin, ready[:]); err != nil || ready[0] != 1 {
				return fmt.Errorf("окно упаковки закрыто")
			}
		}
		progress := flags.Bool("progress", false, "выводить прогресс упаковки")
		level := flags.Int("level", 1, "уровень сжатия: 1, 5 или 9")
		password := flags.Bool("password", false, "запросить пароль шифрования")
		workers := flags.Int("j", 0, "параллельные файлы собственного ZIP-кодировщика (1–8, 0 автоматически)")
		if err := flags.Parse(args[1:]); err != nil {
			return err
		}
		if flags.NArg() != 2 {
			return fmt.Errorf("укажите каталог и новый архив")
		}
		if *workers < 0 || *workers > 8 {
			return fmt.Errorf("допустимо 0–8 работников")
		}
		if *level != 1 && *level != 5 && *level != 9 {
			return fmt.Errorf("уровень сжатия должен быть 1, 5 или 9")
		}
		return pack(flags.Arg(0), flags.Arg(1), *password, *workers, *level, *progress)
	}
	if args[0] != "list" && args[0] != "read" {
		return fmt.Errorf("неизвестная команда %q", args[0])
	}
	cp := flags.Uint("cp", 0, "кодовая страница старых ZIP")
	if err := flags.Parse(args[1:]); err != nil {
		return err
	}
	read := args[0] == "read"
	if (!read && flags.NArg() != 1) || (read && flags.NArg() != 2) {
		return fmt.Errorf("укажите архив и, для read, имя файла")
	}
	archive, err := filepath.Abs(flags.Arg(0))
	if err != nil {
		return err
	}
	options := []string{"l", "-sccUTF-8"}
	if !read && *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
		if err := fastzip.List(archive, os.Stdout); !errors.Is(err, fastzip.ErrBackend) {
			return err
		}
	}
	if read {
		options = []string{"x", "-so", "-spd", "-bso0", "-bsp0"}
	}
	if *cp != 0 {
		options = append(options, "-mcp="+strconv.FormatUint(uint64(*cp), 10))
	}
	options = append(options, "--", archive)
	if read {
		member := flags.Arg(1)
		if *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
			err := fastzip.Read(archive, member, os.Stdout)
			if !errors.Is(err, fastzip.ErrBackend) {
				return err
			}
		}
		if member == "" || strings.HasPrefix(member, "@") {
			return fmt.Errorf("неподдерживаемое имя элемента")
		}
		options = append(options, member)
	}
	return sevenzip.ReadArchive(archive, options...)
}
