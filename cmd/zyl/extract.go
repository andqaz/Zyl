// Распаковка в рабочий каталог на целевом томе и публикация результатов после успешного завершения.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"path/filepath"
	"runtime/debug"
	"strconv"
	"strings"
	"zyl/internal/diskimage"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
	"zyl/internal/zipname"
)

func extractCommand(args []string) error {
	// Параметры принадлежат одной подкоманде и не изменяют глобальный набор флагов.
	flags := flag.NewFlagSet("extract", flag.ContinueOnError)
	// Ноль передаёт выбор параллелизма ядру, положительное значение задаёт бюджет работников.
	workers := flags.Int("j", 0, "число параллельных декодеров (1–8)")
	// Флаг выбирает внешний декодер для форматов и методов, требующих его поддержки.
	native := flags.Bool("native", false, "использовать установленный 7-Zip, в том числе для архивов с паролем")
	// При нуле используется стандартное распознавание. Явная кодовая страница нужна старым именам ZIP.
	cp := flags.Uint("cp", 0, "кодовая страница ZIP для системного 7-Zip")
	// При единственной корневой папке допускается публикация её содержимого под исходным именем.
	smart := flags.Bool("smart", false, "публиковать единственный корневой каталог рядом с архивом")
	// Пользователь может потребовать отдельную папку с именем архива.
	wrap := flags.Bool("wrap", false, "при быстрой распаковке всегда создавать папку с именем архива")
	// Отчёты служат протоколом обмена с окном прогресса.
	showProgress := flags.Bool("progress", false, "выводить процент записи")
	// Ошибка разбора возвращается до открытия файлов.
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 2 || *workers < 0 || *workers > 8 {
		return fmt.Errorf("zyl extract [-j 1..8] [-native] [-cp N] АРХИВ НОВАЯ_ПАПКА")
	}
	// Рабочий словарь RAR живёт всю операцию. Уменьшаем запас кучи для
	// краткоживущих заголовков, сохраняя явную настройку среды пользователя.
	if !*native && strings.EqualFold(filepath.Ext(flags.Arg(0)), ".rar") && os.Getenv("GOGC") == "" {
		previous := debug.SetGCPercent(30)
		defer debug.SetGCPercent(previous)
	}
	// Абсолютный путь не зависит от рабочего каталога декодера.
	archive, err := filepath.Abs(flags.Arg(0))
	if err != nil {
		return err
	}
	// Публикация происходит после проверки всех извлечённых данных.
	target, err := filepath.Abs(flags.Arg(1))
	if err != nil {
		return err
	}
	if _, err = os.Lstat(target); err == nil && !*smart {
		return fmt.Errorf("каталог назначения уже существует: %s", target)
	} else if err != nil && !os.IsNotExist(err) {
		return err
	}
	// Промежуточное дерево и назначение находятся на одном томе.
	stage, err := os.MkdirTemp(filepath.Dir(target), ".zyl-extract-")
	if err != nil {
		return err
	}
	defer func() { os.RemoveAll(stage) }()
	builtIn := !diskimage.Supported(archive) && !*native && (*cp == 0 || (strings.EqualFold(filepath.Ext(archive), ".zip") && zipname.Supported(*cp)))
	if format := tarstream.Format(archive); format != "" {
		builtIn = true
		var report func(int)
		if *showProgress {
			report = func(n int) { fmt.Fprintln(os.Stdout, "PROGRESS", n) }
		}
		err = tarstream.ExtractFile(archive, stage, *workers, report)
	} else if builtIn {
		// Пустой обработчик исключает подсчёт прогресса для обычного CLI.
		var notify func(int)
		if *showProgress {
			notify = func(v int) { fmt.Fprintln(os.Stdout, "PROGRESS", v) }
		}
		if single := tarstream.SingleFormat(archive); single != "" {
			name, nameErr := tarstream.SingleName(archive)
			if nameErr != nil {
				return nameErr
			}
			err = decompressFile(archive, filepath.Join(stage, name), *workers, notify)
		} else {
			err = unpack.ExtractProgressCodePage(archive, stage, *workers, notify, *cp)
		}
	}
	if !builtIn || errors.Is(err, unpack.ErrNative) {
		// Шифрование или ссылка могут встретиться после обычных записей RAR.
		// Повторный декодер должен получить чистый каталог, особенно при ключе -aos.
		if errors.Is(err, unpack.ErrNative) && strings.EqualFold(filepath.Ext(archive), ".rar") {
			if err := os.RemoveAll(stage); err != nil {
				return err
			}
			stage, err = os.MkdirTemp(filepath.Dir(target), ".zyl-extract-")
			if err != nil {
				return err
			}
		}
		// Нативный декодер получает целевой рабочий каталог и лимит потоков.
		opts := []string{"x", "-y", "-aos", sevenzip.ThreadOption(*workers), "-o" + stage}
		if *showProgress {
			opts = append(opts, "-bsp1", "-bso0")
		}
		if *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
			*cp, err = zipname.DetectFile(archive)
			if err != nil {
				return err
			}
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
	volume, err := dmgVolume(archive)
	if err != nil {
		return err
	}
	output, err := volumeOutput(stage, volume)
	if err != nil {
		return err
	}
	if *smart {
		err = publishSmart(output, target, !*wrap)
	} else {
		err = publish.Move(output, target)
	}
	if err == nil && (tarstream.Format(archive) != "" || tarstream.SingleFormat(archive) != "") && *showProgress {
		fmt.Fprintln(os.Stdout, "PROGRESS", 100)
	}
	return err
}
