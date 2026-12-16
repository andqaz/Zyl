// Распаковка в рабочий каталог на целевом томе и публикация результатов после успешного завершения.
package main

import (
	"errors"
	"flag"
	"fmt"
	sz "github.com/bodgit/sevenzip"
	"os"
	"path/filepath"
	"runtime/debug"
	"strconv"
	"zyl/internal/diskimage"
	"zyl/internal/fileprogress"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
	"zyl/internal/volumes"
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
	files := flags.Bool("progress-files", false, "показывать текущий файл")
	showProgress := flags.Bool("progress", false, "выводить процент записи")
	linkReport := flags.Bool("report-absolute-links", false, "сообщить число пропущенных системных ссылок через дескриптор 3")
	// Ошибка разбора возвращается до открытия файлов.
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 2 || *workers < 0 || *workers > 8 {
		return fmt.Errorf("zyl extract [-j 1..8] [-native] [-cp N] АРХИВ НОВАЯ_ПАПКА")
	}
	// Рабочий словарь RAR живёт всю операцию. Уменьшаем запас кучи для
	// краткоживущих заголовков, сохраняя явную настройку среды пользователя.
	if *files {
		fileprogress.Enable()
		defer fileprogress.Disable()
	}
	format := tarstream.Detect(flags.Arg(0))
	if !*native && format == ".rar" && os.Getenv("GOGC") == "" {
		// Словарь solid RAR живёт до конца распаковки. Оставляем меньше
		// свободной кучи для временных заголовков при большом входе.
		budget := 30
		if info, statErr := os.Stat(flags.Arg(0)); statErr == nil && info.Size() >= 64<<20 {
			budget = 10
		}
		previous := debug.SetGCPercent(budget)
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
	builtIn := !diskimage.Readable(format) && !*native && (*cp == 0 || (format == ".zip" && zipname.Supported(*cp)))
	var notify func(int)
	var onSkipped func()
	var skipped int
	if *linkReport {
		onSkipped = func() { skipped++ }
	}
	if *showProgress {
		notify = func(v int) { fmt.Fprintln(os.Stdout, "PROGRESS", v) }
	}
	if tarstream.Format(format) != "" {
		builtIn = true
		err = tarstream.ExtractFile(archive, stage, *workers, notify)
	} else if single := tarstream.SingleFormat(format); single != "" {
		builtIn = true
		name, nameErr := tarstream.SingleName(archive)
		if nameErr != nil {
			return nameErr
		}
		fileprogress.Current(name)
		err = decompressFile(archive, filepath.Join(stage, name), single, *workers, notify)
	} else if builtIn {
		err = unpack.ExtractWithLinkPolicy(archive, stage, format, *workers, notify, *cp, onSkipped)
		// При незашифрованном заголовке 7z запрос пароля возникает лишь
		// во время чтения данных. Не путать его с повреждением потока LZMA.
		var encrypted *sz.ReadError
		if errors.As(err, &encrypted) && encrypted.Encrypted {
			return fmt.Errorf("encrypted 7z data: %w", err)
		}
	}
	// Для внешнего декодера и очень длинных серий нужен единый путь.
	retry := errors.Is(err, volumes.ErrManyParts)
	nativeRequired := !builtIn || errors.Is(err, unpack.ErrNative)
	if _, split := volumes.Base(archive); split && (retry || nativeRequired) {
		archive, err = volumes.Join(archive, filepath.Dir(target))
		if err != nil {
			return err
		}
		defer os.Remove(archive)
		if retry {
			err = unpack.ExtractWithLinkPolicy(archive, stage, format, *workers, notify, *cp, onSkipped)
			nativeRequired = errors.Is(err, unpack.ErrNative)
		}
	}
	if err == nil && skipped > 0 {
		report := os.NewFile(3, "absolute-links")
		if report == nil {
			return fmt.Errorf("missing link report channel")
		}
		if info, err := report.Stat(); err != nil || info.Mode()&os.ModeNamedPipe == 0 {
			return fmt.Errorf("invalid link report channel")
		}
		_, writeErr := fmt.Fprintln(report, skipped)
		closeErr := report.Close()
		if err := errors.Join(writeErr, closeErr); err != nil {
			return err
		}
	}
	if nativeRequired {
		// Шифрование или ссылка могут встретиться после обычных записей RAR.
		// Повторный декодер должен получить чистый каталог, особенно при ключе -aos.
		if errors.Is(err, unpack.ErrNative) && format == ".rar" {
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
			if fileprogress.Enabled() {
				opts = append(opts, "-bsp1", "-bso1", "-bb1", "-sccUTF-8")
			} else {
				opts = append(opts, "-bsp1", "-bso0")
			}
		}
		if *cp == 0 && format == ".zip" {
			*cp, err = zipname.DetectFile(archive)
			if err != nil {
				return err
			}
		}
		if *cp != 0 {
			opts = append(opts, "-mcp="+strconv.FormatUint(uint64(*cp), 10))
		}
		opts = append(opts, "--", archive)
		err = sevenzip.ReadArchive(format, opts...)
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
	if err == nil && (tarstream.Format(format) != "" || tarstream.SingleFormat(format) != "") && *showProgress {
		fmt.Fprintln(os.Stdout, "PROGRESS", 100)
	}
	return err
}
