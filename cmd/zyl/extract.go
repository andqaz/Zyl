// Распаковка в рабочий каталог на целевом томе и публикация результатов после успешного завершения.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"path/filepath"
	"strconv"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/unpack"
)

func extractCommand(args []string) error {
	flags := flag.NewFlagSet("extract", flag.ContinueOnError)
	workers := flags.Int("j", 0, "число параллельных декодеров (1–8)")
	native := flags.Bool("native", false, "использовать установленный 7-Zip, в том числе для архивов с паролем")
	cp := flags.Uint("cp", 0, "кодовая страница ZIP для системного 7-Zip")
	smart := flags.Bool("smart", false, "публиковать единственный корневой каталог рядом с архивом")
	wrap := flags.Bool("wrap", false, "при быстрой распаковке всегда создавать папку с именем архива")
	showProgress := flags.Bool("progress", false, "выводить процент записи")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 2 || *workers < 0 || *workers > 8 {
		return fmt.Errorf("zyl extract [-j 1..8] [-native] [-cp N] АРХИВ НОВАЯ_ПАПКА")
	}
	archive, err := filepath.Abs(flags.Arg(0))
	if err != nil {
		return err
	}
	target, err := filepath.Abs(flags.Arg(1))
	if err != nil {
		return err
	}
	if _, err = os.Lstat(target); err == nil && !*smart {
		return fmt.Errorf("каталог назначения уже существует: %s", target)
	} else if err != nil && !os.IsNotExist(err) {
		return err
	}
	stage, err := os.MkdirTemp(filepath.Dir(target), ".zyl-extract-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	if !*native && *cp == 0 {
		var notify func(int)
		if *showProgress {
			notify = func(v int) { fmt.Fprintln(os.Stdout, "PROGRESS", v) }
		}
		err = unpack.ExtractProgress(archive, stage, *workers, notify)
	}
	if *native || *cp != 0 || errors.Is(err, unpack.ErrNative) {
		opts := []string{"x", "-y", "-aos", sevenzip.ThreadOption(*workers), "-o" + stage}
		if *showProgress {
			opts = append(opts, "-bsp1", "-bso0")
		}
		if *cp != 0 {
			opts = append(opts, "-mcp="+strconv.FormatUint(uint64(*cp), 10))
		}
		opts = append(opts, "--", archive)
		err = sevenzip.ReadArchive(archive, opts...)
	}
	if err != nil {
		return err
	}
	if *smart {
		return publishSmart(stage, target, !*wrap)
	}
	return publish.Move(stage, target)
}
