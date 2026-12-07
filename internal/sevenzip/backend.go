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
)

// Run выполняет операцию в dir, передавая стандартные потоки для паролей и потокового чтения.
func Run(dir string, args ...string) error {
	bin, err := systemEngine()
	if err != nil {
		return err
	}
	return execute(bin, dir, args)
}

func systemEngine() (string, error) {
	candidates := []string{"7zz", "7z"}
	if runtime.GOOS == "windows" {
		if exe, err := os.Executable(); err == nil {
			candidates = append([]string{filepath.Join(filepath.Dir(exe), "7z.exe")}, candidates...)
		}
		candidates = append(candidates, filepath.Join(os.Getenv("ProgramFiles"), "7-Zip", "7z.exe"))
	}
	for _, candidate := range candidates {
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
func Pack7z(dir, archive, member string, password bool, workers, level int, progress bool) error {
	args := profile(workers)
	if level != 1 {
		args = []string{"a", "-t7z", fmt.Sprintf("-mx=%d", level), "-m0=LZMA2", ThreadOption(workers), "-ms=off", "-mf=off", "-snl", "-spd"}
	}
	if password {
		args = append(args, "-p", "-mhe=on")
	}
	if progress {
		args = append(args, "-bsp1", "-bso0")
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

func profile(workers int) []string {
	return []string{"a", "-t7z", "-mx=1", "-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0", ThreadOption(workers), "-ms=off", "-mf=off", "-snl", "-spd"}
}

func runBundled(dir string, args []string) error {
	engine, err := bundledEngine()
	if err != nil {
		return err
	}
	return execute(engine, dir, args)
}

func bundledEngine() (string, error) {
	location, err := os.Executable()
	if err != nil {
		return "", err
	}
	name := "zyl-7zr"
	if runtime.GOOS == "windows" {
		name += ".exe"
	}
	engine := filepath.Join(filepath.Dir(location), name)
	if _, err := os.Stat(engine); os.IsNotExist(err) {
		return systemEngine()
	} else if err != nil {
		return "", err
	}
	return engine, nil
}

// Decoder возвращает путь к системному декодеру с полным набором методов либо к поставляемому 7zr.
func Decoder() (string, error) {
	if bin, err := systemEngine(); err == nil {
		return bin, nil
	}
	return bundledEngine()
}

// ReadArchive запускает чтение с полным системным набором кодеков или поставляемым декодером 7z.
func ReadArchive(archive string, args ...string) error {
	if !strings.EqualFold(filepath.Ext(archive), ".7z") {
		return Run("", args...)
	}
	engine, err := Decoder()
	if err != nil {
		return err
	}
	return execute(engine, "", args)
}

func execute(engine, dir string, args []string) error {
	cmd := exec.Command(engine, args...)
	cmd.Dir = dir
	cmd.Stdin, cmd.Stdout, cmd.Stderr = os.Stdin, os.Stdout, os.Stderr
	return cmd.Run()
}

// Add7z формирует отдельный выходной архив. Существующие записи сохраняются при совпадении имени.
func Add7z(dir, source, target string, password bool, workers int) error {
	engine, err := bundledEngine()
	if err != nil {
		return err
	}
	if !password {
		cmd := exec.Command(engine, "l", "-slt", "-ba", "-sccUTF-8", "--", source)
		pipe, err := cmd.StdoutPipe()
		if err != nil {
			return err
		}
		if err := cmd.Start(); err != nil {
			return err
		}
		s := bufio.NewScanner(pipe)
		s.Buffer(make([]byte, 4096), 1<<20)
		encrypted := false
		for s.Scan() {
			if strings.TrimSpace(s.Text()) == "Encrypted = +" {
				encrypted = true
			}
		}
		scanErr := s.Err()
		pipe.Close()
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
	args := profile(workers)
	args = append(args, "-u-", "-up1q1r2x1y1z1w1!"+target)
	if password {
		args = append(args, "-p", "-mhe=on")
	}
	return execute(engine, dir, append(args, "--", source, "."))
}
