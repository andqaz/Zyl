// Консольная точка входа Zyl для упаковки и чтения отдельных элементов архива.
package main

import (
	"archive/tar"
	"errors"
	"flag"
	"fmt"
	rar "github.com/nwaples/rardecode/v2"
	"golang.org/x/text/unicode/norm"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/cab"
	"zyl/internal/diskimage"
	"zyl/internal/fastzip"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/zipname"
)

var operationLease func([]string) func()

func main() {
	if operationLease != nil {
		if release := operationLease(os.Args[1:]); release != nil {
			defer release()
		}
	}
	// Ошибка команды попадает в stderr и превращается в ненулевой код процесса.
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func run(args []string) error {
	if len(args) == 1 && args[0] == "--version" {
		fmt.Println("Zyl 1.2.6")
		return nil
	}
	if len(args) == 0 {
		return fmt.Errorf("zyl compress ФАЙЛ СЖАТЫЙ_ФАЙЛ | decompress СЖАТЫЙ_ФАЙЛ НОВЫЙ_ФАЙЛ | pack [-j N] [-password] [-solid] ИСТОЧНИК АРХИВ | extract [-j N] [-native] АРХИВ НОВАЯ_ПАПКА | add [-j N] АРХИВ КАТАЛОГ НОВЫЙ_АРХИВ | list [-cp N] АРХИВ | read [-cp N] АРХИВ ФАЙЛ | replace ZIP ЭЛЕМЕНТ ФАЙЛ НОВЫЙ_ZIP")
	}
	if args[0] == "desktop-job" {
		return desktopJob(args[1:])
	}
	if args[0] == "extract" {
		return extractCommand(args[1:])
	}
	if args[0] == "catalog" {
		flags := flag.NewFlagSet("catalog", flag.ContinueOnError)
		cp := flags.Uint("cp", 0, "кодовая страница ZIP")
		if err := flags.Parse(args[1:]); err != nil {
			return err
		}
		if flags.NArg() != 1 {
			return fmt.Errorf("zyl catalog [-cp N] АРХИВ")
		}
		return writeCatalog(flags.Arg(0), *cp)
	}
	if args[0] == "add" {
		return addCommand(args[1:])
	}
	if args[0] == "replace" {
		if len(args) != 5 {
			return fmt.Errorf("zyl replace ZIP ЭЛЕМЕНТ ФАЙЛ НОВЫЙ_ZIP")
		}
		// Уникальное рабочее имя позволяет подготовить результат до публикации под запрошенным именем.
		f, err := os.CreateTemp(filepath.Dir(args[4]), ".zyl-replace-*")
		if err != nil {
			return err
		}
		defer os.Remove(f.Name())
		err = fastzip.Replace(args[1], args[2], args[3], f)
		// Завершение записи может обнаружить ошибку уже после успешной передачи данных.
		closeErr := f.Close()
		if err != nil {
			return err
		}
		if closeErr != nil {
			return closeErr
		}
		return publish.Move(f.Name(), args[4])
	}
	// Параметры принадлежат одной подкоманде и не изменяют глобальный набор флагов.
	flags := flag.NewFlagSet(args[0], flag.ContinueOnError)
	if args[0] == "decompress" {
		if len(args) != 3 {
			return fmt.Errorf("zyl decompress СЖАТЫЙ_ФАЙЛ НОВЫЙ_ФАЙЛ")
		}
		return decompressFile(args[1], args[2], 0, nil)
	}
	if args[0] == "pack" || args[0] == "compress" {
		// Процесс ожидает присоединения к Windows Job до создания файлов и запуска кодировщика.
		if os.Getenv("ZYL_WAIT_FOR_OWNER") == "1" {
			// Один байт подтверждает, что родитель успел включить процесс в задание Windows.
			var ready [1]byte
			// Конец ввода до подтверждения означает, что окно-владелец закрылось.
			if _, err := io.ReadFull(os.Stdin, ready[:]); err != nil || ready[0] != 1 {
				return fmt.Errorf("окно упаковки закрыто")
			}
		}
		// Отчёты служат протоколом обмена с окном прогресса.
		progress := flags.Bool("progress", false, "выводить прогресс упаковки")
		solid := flags.Bool("solid", false, "объединить файлы в solid-блоки 7z")
		// Уровень кодирования передаётся и собственному ZIP-пути, и внешнему архиватору.
		level := flags.Int("level", 1, "уровень сжатия: 1, 5 или 9")
		// Флаг разрешает запрос пароля. Сам секрет не попадает в аргументы этой команды.
		password := flags.Bool("password", false, "запросить пароль шифрования")
		// Ноль передаёт выбор параллелизма ядру, положительное значение задаёт бюджет работников.
		workers := flags.Int("j", 0, "параллельные файлы собственного ZIP-кодировщика (1–8, 0 автоматически)")
		// Ошибка разбора возвращается до открытия файлов.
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
		if args[0] == "compress" && tarstream.SingleFormat(flags.Arg(1)) == "" {
			return fmt.Errorf("ожидается .gz, .xz, .zst, .bz2 или .lz4")
		}
		return pack(flags.Arg(0), flags.Arg(1), *password, *workers, *level, *progress, *solid)
	}
	if len(args) == 3 && args[0] == "check-stream" && args[1] == "--" {
		return checkStream(args[2])
	}
	if args[0] != "list" && args[0] != "read" {
		return fmt.Errorf("неизвестная команда %q", args[0])
	}
	// При нуле используется стандартное распознавание. Явная кодовая страница нужна старым именам ZIP.
	cp := flags.Uint("cp", 0, "кодовая страница старых ZIP")
	// Ошибка разбора возвращается до открытия файлов.
	if err := flags.Parse(args[1:]); err != nil {
		return err
	}
	// Команда чтения выводит байты файла, команда списка — сведения о записях.
	read := args[0] == "read"
	if (!read && flags.NArg() != 1) || (read && flags.NArg() != 2) {
		return fmt.Errorf("укажите архив и, для read, имя файла")
	}
	// Абсолютный путь сохраняет смысл при запуске внешнего декодера.
	archive, err := filepath.Abs(flags.Arg(0))
	if err != nil {
		return err
	}
	// Список ключей уточняется по режиму и кодовой странице.
	if tarstream.SingleFormat(archive) != "" {
		if read {
			return readSingle(archive, flags.Arg(1), os.Stdout)
		}
		entry, err := singleMember(archive)
		if err != nil {
			return err
		}
		_, err = fmt.Fprintf(os.Stdout, "%12d  %q\n", entry.Size, entry.Name)
		return err
	}
	if tarstream.Format(archive) != "" {
		if read {
			return tarstream.ReadMember(archive, flags.Arg(1), os.Stdout)
		}
		return tarstream.Visit(archive, func(h *tar.Header, _ io.Reader) error {
			_, err := fmt.Fprintf(os.Stdout, "%12d  %q\n", h.Size, h.Name)
			return err
		})
	}
	if !read && strings.EqualFold(filepath.Ext(archive), ".cab") {
		a, err := cab.Open(archive)
		if err == nil {
			defer a.Close()
			for _, file := range a.Files {
				if _, err := fmt.Fprintf(os.Stdout, "%12d  %q\n", file.Size, file.Name); err != nil {
					return err
				}
			}
			return nil
		}
		if !errors.Is(err, cab.ErrUnsupported) {
			return err
		}
	}
	if !read && strings.EqualFold(filepath.Ext(archive), ".rar") {
		files, err := rar.List(archive)
		if err == nil {
			for _, f := range files {
				if _, err := fmt.Fprintf(os.Stdout, "%12d  %q\n", f.UnPackedSize, f.Name); err != nil {
					return err
				}
			}
			return nil
		}
	}
	options := []string{"l", "-sccUTF-8"}
	if !read && *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
		// Только специальная ошибка требует повторной попытки через внешний декодер.
		if err := fastzip.List(archive, os.Stdout); !errors.Is(err, fastzip.ErrBackend) {
			return err
		}
	}
	if read {
		options = []string{"x", "-so", "-spd", "-ssc", "-bso0", "-bsp0"}
	}
	if *cp != 0 {
		options = append(options, "-mcp="+strconv.FormatUint(uint64(*cp), 10))
	}
	options = append(options, "--", archive)
	if read {
		// Внутреннее имя файла передаётся декодеру отдельно от пути к архиву.
		member := flags.Arg(1)
		if *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
			// Ошибку самого файла нужно отличить от запроса другого декодера.
			err := fastzip.Read(archive, member, os.Stdout)
			if !errors.Is(err, fastzip.ErrBackend) {
				return err
			}
		}
		if member == "" || strings.HasPrefix(member, "@") {
			return fmt.Errorf("неподдерживаемое имя элемента")
		}
		if diskimage.Supported(archive) {
			// 7-Zip возвращает успех и пустой поток при отсутствии совпадений.
			// Просмотрщик должен отличать этот случай от файла нулевой длины.
			members, volume, err := catalogWithVolume(archive)
			if err != nil {
				return err
			}
			found := false
			lookup := strings.ReplaceAll(member, "\\", "/")
			if volume != "" {
				lookup = norm.NFD.String(member)
			}
			for _, entry := range members {
				if entry.Directory {
					continue
				}
				if volume != "" {
					if norm.NFD.String(entry.Name) == lookup {
						return readHFSMember(archive, volume+"/"+entry.Name)
					}
				} else if entry.Name == lookup {
					found = true
					break
				}
			}
			if !found {
				return fmt.Errorf("файл отсутствует в образе: %s", member)
			}
		}
		options = append(options, member)
	}
	if read && *cp == 0 && strings.EqualFold(filepath.Ext(archive), ".zip") {
		page, err := zipname.DetectFile(archive)
		if err != nil {
			return err
		}
		if page != 0 {
			options = append([]string{options[0], "-mcp=" + strconv.Itoa(int(page))}, options[1:]...)
		}
	}
	return sevenzip.ReadArchive(archive, options...)
}
