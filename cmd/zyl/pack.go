// Проверка путей и публикация полностью сформированного ZIP или 7z без перезаписи существующего файла.
package main

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"zyl/internal/cab"
	"zyl/internal/diskimage"
	"zyl/internal/fastzip"
	"zyl/internal/fileprogress"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/volumes"
)

type packOptions struct {
	volumeMiB int64
	verify    bool
	skipEmpty bool
}

func printPackProgress(n int) { fmt.Fprintln(os.Stdout, "PROGRESS", n) }

func pack(source, target string, password bool, workers, level int, progress, solid bool, options packOptions) error {
	// Разрешаем путь до любых смен рабочих каталогов.
	root, err := filepath.Abs(source)
	if err != nil {
		return err
	}
	root, err = filepath.EvalSymlinks(root)
	if err != nil {
		return err
	}
	// Для файла и каталога различается выбор корня упаковки.
	info, err := os.Stat(root)
	if err != nil {
		return err
	}
	if !info.IsDir() && !info.Mode().IsRegular() {
		return fmt.Errorf("ожидается каталог или обычный файл для упаковки")
	}
	target, err = filepath.Abs(target)
	if err != nil {
		return err
	}
	// Реальный родитель нужен для проверки назначения относительно исходного дерева.
	parent, err := filepath.EvalSymlinks(filepath.Dir(target))
	if err != nil {
		return err
	}
	target = filepath.Join(parent, filepath.Base(target))
	// Относительный путь нужен для проверки вложенности или для имени записи без абсолютного префикса.
	rel, err := filepath.Rel(root, target)
	if err == nil && filepath.IsLocal(rel) {
		return fmt.Errorf("сохраните архив вне входного каталога")
	}
	// Расширение конечного имени определяет контейнер.
	format := strings.ToLower(filepath.Ext(target))
	if options.volumeMiB < 0 || options.volumeMiB > (1<<43)-1 || (options.volumeMiB != 0 && format != ".zip" && format != ".7z") {
		return fmt.Errorf("укажите размер тома ZIP или 7z в целых МиБ")
	}
	if options.skipEmpty && format != ".cab" {
		return fmt.Errorf("-skip-empty-dirs применяется только к CAB")
	}
	if options.verify && format != ".zip" && format != ".7z" {
		return fmt.Errorf("-verify поддерживает ZIP и 7z")
	}
	tarFormat := tarstream.Format(target)
	single := tarstream.SingleFormat(target)
	if single != "" && (password || !info.Mode().IsRegular()) {
		return fmt.Errorf("для этого формата нужен один обычный файл без пароля")
	}
	if tarFormat != "" {
		format = tarFormat
		if password {
			return fmt.Errorf("TAR не поддерживает пароль")
		}
	}
	if diskimage.Supported(target) && password {
		return fmt.Errorf("образ диска не поддерживает пароль")
	}
	if format == ".cab" && password {
		return fmt.Errorf("CAB не поддерживает пароль")
	}
	if solid && format != ".7z" {
		return fmt.Errorf("-solid применяется только к 7z")
	}
	if !diskimage.Supported(target) && format != ".zip" && format != ".7z" && format != ".cab" && tarFormat == "" && single == "" {
		return fmt.Errorf("ожидается .iso, .dmg, .gz (.gzip), .xz, .zst, .bz2, .lz4, .cab, .zip, .7z, .tar, .tar.zst, .tar.gz (.tgz), .tar.xz (.txz), .tar.lz4 или .tar.bz2 (.tbz, .tbz2)")
	}
	if _, err = os.Lstat(target); err == nil {
		return fmt.Errorf("архив уже существует")
	} else if !os.IsNotExist(err) {
		return err
	}
	// Потоковым писателям достаточно одного эксклюзивно открытого файла.
	// Внешним кодировщикам и операциям с томами нужен отдельный каталог.
	var report func(int)
	if progress {
		report = printPackProgress
	}
	plainZip := format == ".zip" && !password
	stream := single != "" || tarFormat != "" || format == ".cab" || plainZip
	var temp string
	var output *os.File
	if runtime.GOOS == "windows" && stream && options.volumeMiB == 0 && !options.verify {
		output, err = os.CreateTemp(parent, ".zyl-*"+format)
		if err != nil {
			return err
		}
		temp = output.Name()
		defer func() {
			if temp != "" {
				os.Remove(temp)
			}
		}()
	} else {
		stage, err := os.MkdirTemp(parent, ".zyl-")
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		temp = filepath.Join(stage, "archive"+format)
	}
	if diskimage.Supported(target) {
		if err := diskimage.Create(root, temp, workers, report); err != nil {
			return err
		}
	} else if stream {
		if plainZip && options.volumeMiB > 0 && !options.verify {
			return volumes.Create(temp, target, options.volumeMiB<<20, func(out io.Writer) error {
				return fastzip.PackProgress(root, out, workers, level, report)
			})
		}
		if output == nil {
			output, err = os.Create(temp)
			if err != nil {
				return err
			}
		}
		if plainZip {
			err = fastzip.PackProgress(root, output, workers, level, report)
		} else if single != "" {
			err = tarstream.SingleFile(root, output, single, true, workers, level, report)
		} else if format == ".cab" {
			err = cab.PackWithOptions(root, output, workers, level, report, options.skipEmpty)
		} else {
			err = tarstream.Pack(root, output, format, workers, level, report)
		}
		closeErr := output.Close()
		if err != nil {
			return err
		}
		if closeErr != nil {
			return closeErr
		}
	} else if format == ".7z" {
		// Рабочий каталог и относительное имя входа передаются кодировщику раздельно.
		dir, member := root, "."
		if !info.IsDir() {
			dir = filepath.Dir(root)
			member = "." + string(filepath.Separator) + filepath.Base(root)
		}
		// Ошибка кодировщика оставляет назначение свободным, кандидат очистится при выходе.
		if err := sevenzip.Pack7z(dir, temp, member, password, workers, level, progress, solid); err != nil {
			return err
		}
	} else {
		// Ключи кодировщика зависят от формата, уровня и шифрования.
		args := []string{"a", "-t" + format[1:], fmt.Sprintf("-mx=%d", level), "-snl", sevenzip.ThreadOption(workers)}
		args = append(args, "-mcu=on")
		if progress {
			if fileprogress.Enabled() {
				args = append(args, "-bsp1", "-bso1", "-bb1", "-sccUTF-8")
			} else {
				args = append(args, "-bsp1", "-bso0")
			}
		}
		if password {
			args = append(args, "-p")
			args = append(args, "-mem=AES256")
		}
		// Рабочий каталог и относительное имя входа передаются кодировщику раздельно.
		dir, member := root, "."
		if !info.IsDir() {
			dir = filepath.Dir(root)
			member = "." + string(filepath.Separator) + filepath.Base(root)
		}
		args = append(args, "--", temp, member)
		// До нулевого кода выхода кандидат остаётся в рабочем каталоге.
		if err := sevenzip.Run(dir, args...); err != nil {
			return err
		}
	}
	if options.verify {
		// Проверяем закрытый кандидат до публикации. При ошибке временный
		// каталог удаляется вместе с повреждённым архивом.
		if err := sevenzip.ReadArchive(temp, "t", "-bso0", "-bsp0", "--", temp); err != nil {
			return fmt.Errorf("проверка архива: %w", err)
		}
	}
	if options.volumeMiB > 0 {
		return volumes.Split(temp, target, options.volumeMiB<<20)
	}
	err = publish.Move(temp, target)
	if err == nil {
		temp = ""
	}
	if err == nil && (single != "" || tarFormat != "" || diskimage.Supported(target)) && progress {
		fmt.Fprintln(os.Stdout, "PROGRESS", 100)
	}
	return err
}
