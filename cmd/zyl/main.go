// Консольная точка входа Zyl для упаковки и чтения отдельных элементов архива.
package main

import (
	"archive/tar"
	"bytes"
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
	"zyl/internal/fileprogress"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/unpack"
	"zyl/internal/volumes"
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
		fmt.Println("Zyl 1.8.1")
		return nil
	}
	if len(args) == 0 {
		return fmt.Errorf("zyl repair ИСХОДНЫЙ_ZIP НОВЫЙ_ZIP | compress ФАЙЛ СЖАТЫЙ_ФАЙЛ | decompress СЖАТЫЙ_ФАЙЛ НОВЫЙ_ФАЙЛ | hash [-algo sha256|sha512|crc32|md5] ФАЙЛ [СУММА] | hash [-create-manifest | -compare SHA256.json | -manifest SHA256.json] КАТАЛОГ | compare [-password] [-cp N] [-plan ПЛАН] АРХИВ КАТАЛОГ | update-zip ZIP КАТАЛОГ ПЛАН ВЫБОР НОВЫЙ_ZIP | pack [-volume МиБ] [-j N] [-password] [-solid] [-verify] [-skip-empty-dirs] ИСТОЧНИК АРХИВ | extract [-j N] [-native] АРХИВ НОВАЯ_ПАПКА | add [-j N] АРХИВ КАТАЛОГ НОВЫЙ_АРХИВ | list [-cp N] АРХИВ | read [-cp N] АРХИВ ФАЙЛ | replace ZIP ЭЛЕМЕНТ ФАЙЛ НОВЫЙ_ZIP")
	}
	if args[0] == "update-zip" {
		return updateZIP(args[1:])
	}
	if args[0] == "compare" {
		return compareArchive(os.Stdout, args[1:])
	}
	if args[0] == "repair" {
		return repairCommand(args[1:])
	}
	if args[0] == "repack-stream" {
		return repackStream(args[1:])
	}
	if args[0] == "repack-tar" {
		return repackTAR(args[1:])
	}
	if args[0] == "repack-zip" {
		return repackZIP(args[1:])
	}
	if args[0] == "hash" {
		return hashCommand(args[1:])
	}
	if args[0] == "desktop-job" {
		return desktopJob(args[1:])
	}
	if args[0] == "extract" {
		return extractCommand(args[1:])
	}
	if args[0] == "catalog" {
		flags := flag.NewFlagSet("catalog", flag.ContinueOnError)
		dated := flags.Bool("viewer-dates", false, "двоичный каталог с датами файлов")
		viewer := flags.Bool("viewer", false, "двоичный каталог для окна Zyl")
		cp := flags.Uint("cp", 0, "кодовая страница ZIP")
		if err := flags.Parse(args[1:]); err != nil {
			return err
		}
		if flags.NArg() != 1 {
			return fmt.Errorf("zyl catalog [-cp N] АРХИВ")
		}
		if *dated {
			return emitCatalog(flags.Arg(0), *cp, os.Stdin, os.Stdout, writeDatedCatalog)
		}
		if *viewer {
			return emitCatalog(flags.Arg(0), *cp, os.Stdin, os.Stdout, writeViewerCatalog)
		}
		return encodeCatalog(flags.Arg(0), *cp, os.Stdin, os.Stdout)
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
		return decompressFile(args[1], args[2], tarstream.Detect(args[1]), 0, nil)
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
		files := flags.Bool("progress-files", false, "показывать текущий файл")
		verify := flags.Bool("verify", false, "проверить ZIP или 7z перед публикацией")
		volume := flags.Int64("volume", 0, "размер тома ZIP или 7z в МиБ, 0 — без разделения")
		skipEmpty := flags.Bool("skip-empty-dirs", false, "пропустить пустые папки при создании CAB")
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
			return fmt.Errorf("ожидается .gz (.gzip), .xz, .zst, .bz2 или .lz4")
		}
		// Явное -solid=false сохраняет возможность независимого извлечения.
		if *level == 1 && strings.EqualFold(filepath.Ext(flags.Arg(1)), ".7z") {
			explicit := false
			flags.Visit(func(f *flag.Flag) {
				if f.Name == "solid" {
					explicit = true
				}
			})
			if !explicit {
				*solid = true
			}
		}
		if *files {
			fileprogress.Enable()
			defer fileprogress.Disable()
		}
		return pack(flags.Arg(0), flags.Arg(1), *password, *workers, *level, *progress, *solid,
			packOptions{verify: *verify, skipEmpty: *skipEmpty, volumeMiB: *volume})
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
	format := tarstream.Detect(archive)
	if base, split := volumes.Base(archive); split {
		if _, err := os.Lstat(archive); err != nil {
			return err
		}
		archive = base + ".001"
		format = strings.ToLower(filepath.Ext(base))
		if format == ".zip" && *cp == 0 {
			page, err := selectionCodePage(archive)
			if err != nil {
				return err
			}
			*cp = page
		}
	}
	if tarstream.SingleFormat(format) != "" {
		if read {
			return readSingle(archive, flags.Arg(1), format, os.Stdout)
		}
		entry, err := singleMember(archive, format)
		if err != nil {
			return err
		}
		_, err = fmt.Fprintf(os.Stdout, "%12d  %q\n", entry.Size, entry.Name)
		return err
	}
	if tarstream.Format(format) != "" {
		if read {
			return tarstream.ReadMember(archive, flags.Arg(1), os.Stdout)
		}
		return tarstream.Visit(archive, func(h *tar.Header, _ io.Reader) error {
			_, err := fmt.Fprintf(os.Stdout, "%12d  %q\n", h.Size, h.Name)
			return err
		})
	}
	if !read && format == ".cab" {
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
	if !read && format == ".rar" {
		// При ошибке заголовка весь список выдаст запасной декодер.
		// До завершения обхода не отправляем в stdout частичный результат.
		var listing bytes.Buffer
		err := unpack.VisitRAR(archive, func(f *rar.FileHeader) {
			fmt.Fprintf(&listing, "%12d  %q\n", f.UnPackedSize, f.Name)
		})
		if err == nil {
			_, err = listing.WriteTo(os.Stdout)
			return err
		}
	}
	options := []string{"l", "-sccUTF-8"}
	_, split := volumes.Base(archive)
	if !read && !split && *cp == 0 && format == ".zip" {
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
		if !split && *cp == 0 && format == ".zip" {
			// Ошибку самого файла нужно отличить от запроса другого декодера.
			err := fastzip.Read(archive, member, os.Stdout)
			if !errors.Is(err, fastzip.ErrBackend) {
				return err
			}
		}
		if member == "" || strings.HasPrefix(member, "@") {
			return fmt.Errorf("неподдерживаемое имя элемента")
		}
		if diskimage.Readable(format) {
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
	if read && !split && *cp == 0 && format == ".zip" {
		page, err := selectionCodePage(archive)
		if err != nil {
			return err
		}
		if page != 0 {
			options = append([]string{options[0], "-mcp=" + strconv.Itoa(int(page))}, options[1:]...)
		}
	}
	return sevenzip.ReadArchive(format, options...)
}
