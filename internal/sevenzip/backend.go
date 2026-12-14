// Адаптер нативного 7-Zip CLI для контейнеров 7z, шифрования и выборочного чтения.
package sevenzip

import (
	"bufio"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"zyl/internal/fileprogress"

	"zyl/internal/workload"
)

// Run выполняет операцию в dir, передавая стандартные потоки для паролей и потокового чтения.
func Run(dir string, args ...string) error {
	// Путь к обнаруженному системному кодировщику.
	bin, err := FullEngine()
	if err != nil {
		return err
	}
	return execute(bin, dir, args)
}

// FullEngine находит полный 7-Zip с поддержкой BZip2 и возвращает ошибку, если он недоступен.
func FullEngine() (string, error) {
	// Порядок поиска учитывает разные имена исполняемого файла 7-Zip.
	candidates := []string{"7zz", "7z"}
	if runtime.GOOS == "windows" {
		// Поставляемый декодер ищется относительно исполняемого файла Zyl.
		if exe, err := os.Executable(); err == nil {
			candidates = append([]string{filepath.Join(filepath.Dir(exe), "7z.exe")}, candidates...)
		}
		candidates = append(candidates, filepath.Join(os.Getenv("ProgramFiles"), "7-Zip", "7z.exe"))
	}
	if runtime.GOOS != "windows" {
		if exe, err := os.Executable(); err == nil {
			candidates = append([]string{filepath.Join(filepath.Dir(exe), "7zz")}, candidates...)
		}
	}
	for _, candidate := range candidates {
		// Путь к обнаруженному системному кодировщику.
		bin, err := exec.LookPath(candidate)
		if err != nil {
			continue
		}
		return bin, nil
	}
	return "", fmt.Errorf("для этой операции установите 7-Zip (7zz или 7z)")
}

// Pack7z запускает поставляемый рядом с Zyl кодировщик LZMA2 с изменённым поиском совпадений.
// В отсутствие нативной сборки используется установленный 7-Zip с тем же профилем.
func Pack7z(dir, archive, member string, password bool, workers, level int, progress, solid bool) error {
	// Общие параметры LZMA2 дополняются ключами нужной операции.
	args := profile(workers, solid)
	if level != 1 {
		threads, dictMiB := workload.LZMA2Budget(level, workers)
		method := "-m0=LZMA2"
		if dictMiB > 0 {
			method += fmt.Sprintf(":d=%dm", dictMiB)
		}
		args = []string{"a", "-t7z", fmt.Sprintf("-mx=%d", level), method, ThreadOption(threads), solidOption(solid), "-mf=off", "-snl", "-spd"}
	}
	if password {
		args = append(args, "-p", "-mhe=on")
	}
	if progress {
		if fileprogress.Enabled() {
			args = append(args, "-bsp1", "-bso1", "-bb1", "-sccUTF-8")
		} else {
			args = append(args, "-bsp1", "-bso0")
		}
	}
	args = append(args, "--", archive, member)
	return runBundled(dir, args)
}

// ThreadOption преобразует лимит работников в параметр 7-Zip. Ноль выбирает профиль Zyl.
func ThreadOption(workers int) string {
	if workers == 0 {
		workers = 8
	}
	return "-mmt=" + strconv.Itoa(workers)
}

func solidOption(enabled bool) string {
	if enabled {
		return "-ms=on"
	}
	return "-ms=off"
}

func profile(workers int, solid bool) []string {
	if solid {
		// Ограничиваем объём декодирования при просмотре одной записи.
		// Независимые фрагменты LZMA2 допускают параллельное сжатие.
		workers = workload.BlockWorkers(workers)
		method := "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0"
		if workers > 4 {
			method = "-m0=LZMA2:d=512k:c=512k:fb=32:mf=hc4:a=0"
		}
		return []string{"a", "-t7z", "-mx=1", method, ThreadOption(workers), "-ms=64m", "-mf=off", "-snl", "-spd"}
	}
	return []string{"a", "-t7z", "-mx=1", "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0", ThreadOption(workers), solidOption(solid), "-mf=off", "-snl", "-spd"}
}

func runBundled(dir string, args []string) error {
	// Выбранный исполняемый модуль используется для этого запуска.
	engine, err := Encoder()
	if err != nil {
		return err
	}
	return execute(engine, dir, args)
}

// Encoder возвращает путь к поставляемому LZMA2-кодировщику или к доступному 7-Zip.
func Encoder() (string, error) {
	// Каталог самого Zyl не зависит от рабочего каталога терминала.
	location, err := os.Executable()
	if err != nil {
		return "", err
	}
	// Имя облегчённого модуля дополняется расширением для Windows.
	name := "zyl-7zr"
	if runtime.GOOS == "windows" {
		name += ".exe"
	}
	// Выбранный исполняемый модуль используется для этого запуска.
	engine := filepath.Join(filepath.Dir(location), name)
	// Отсутствующий модуль допускает поиск другого кодировщика.
	if _, err := os.Stat(engine); os.IsNotExist(err) {
		return FullEngine()
	} else if err != nil {
		return "", err
	}
	return engine, nil
}

// Decoder возвращает путь к системному декодеру с полным набором методов либо к поставляемому 7zr.
func Decoder() (string, error) {
	// Путь к обнаруженному системному кодировщику.
	if bin, err := FullEngine(); err == nil {
		return bin, nil
	}
	return Encoder()
}

// ReadArchive запускает чтение с полным системным набором кодеков или поставляемым декодером 7z.
func ReadArchive(archive string, args ...string) error {
	if !strings.EqualFold(filepath.Ext(archive), ".7z") {
		return Run("", args...)
	}
	// Выбранный исполняемый модуль используется для этого запуска.
	engine, err := Decoder()
	if err != nil {
		return err
	}
	return execute(engine, "", args)
}

func execute(engine, dir string, args []string) error {
	// Дочерняя команда получает аргументы раздельно без разбора оболочкой.
	cmd := exec.Command(engine, args...)
	cmd.Dir = dir
	cmd.Stdin, cmd.Stdout, cmd.Stderr = os.Stdin, os.Stdout, os.Stderr
	return cmd.Run()
}

// Add7z формирует отдельный выходной архив. Существующие записи сохраняются при совпадении имени.
func Add7z(dir, source, target string, password bool, workers int) error {
	// Выбранный исполняемый модуль используется для этого запуска.
	engine, err := Encoder()
	if err != nil {
		return err
	}
	if !password {
		// Дочерняя команда получает аргументы раздельно без разбора оболочкой.
		cmd := exec.Command(engine, "l", "-slt", "-ba", "-sccUTF-8", "--", source)
		// Технический листинг разбирается по мере чтения.
		pipe, err := cmd.StdoutPipe()
		if err != nil {
			return err
		}
		// Ошибку запуска нужно отличать от сбоя уже работающего декодера.
		if err := cmd.Start(); err != nil {
			return err
		}
		// Построчный сканер отделяет свойства отдельных записей.
		s := bufio.NewScanner(pipe)
		s.Buffer(make([]byte, 4096), 1<<20)
		// Признак защиты влияет на допустимый режим обновления.
		encrypted := false
		for s.Scan() {
			if strings.TrimSpace(s.Text()) == "Encrypted = +" {
				encrypted = true
			}
		}
		// Сохраняем результат этой стадии отдельно, чтобы не потерять причину неполного чтения.
		scanErr := s.Err()
		pipe.Close()
		// Сохраняем результат этой стадии отдельно, чтобы не потерять причину неполного чтения.
		waitErr := cmd.Wait()
		if scanErr != nil {
			return scanErr
		}
		if waitErr != nil {
			return fmt.Errorf("чтение каталога 7z: %w (для зашифрованного заголовка укажите -password)", waitErr)
		}
		if encrypted {
			return fmt.Errorf("для добавления в зашифрованный 7z укажите -password")
		}
	}
	// Общие параметры LZMA2 дополняются ключами нужной операции.
	args := profile(workers, false)
	args = append(args, "-u-", "-up1q1r2x1y1z1w1!"+target)
	if password {
		args = append(args, "-p", "-mhe=on")
	}
	return execute(engine, dir, append(args, "--", source, "."))
}
