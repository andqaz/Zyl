// Проверка путей и публикация полностью сформированного ZIP или 7z без перезаписи существующего файла.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"zyl/internal/fastzip"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
)

func pack(source, target string, password bool, workers, level int, progress bool) error {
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
	if format != ".zip" && format != ".7z" {
		return fmt.Errorf("ожидается .zip или .7z")
	}
	if _, err = os.Lstat(target); err == nil {
		return fmt.Errorf("архив уже существует")
	} else if !os.IsNotExist(err) {
		return err
	}
	// Рабочее имя создаётся на томе назначения.
	stage, err := os.MkdirTemp(parent, ".zyl-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	// Расширение кандидата должно совпадать с форматом результата.
	temp := filepath.Join(stage, "archive"+format)
	if format == ".zip" && !password {
		// Собственный ZIP-писатель завершает файл до публикации.
		f, err := os.Create(temp)
		if err != nil {
			return err
		}
		// Функция отчёта задаётся только для запрошенного прогресса.
		var report func(int)
		if progress {
			report = func(n int) { fmt.Fprintln(os.Stdout, "PROGRESS", n) }
		}
		err = fastzip.PackProgress(root, f, workers, level, report)
		// Завершение записи может обнаружить ошибку уже после успешной передачи данных.
		closeErr := f.Close()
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
		if err := sevenzip.Pack7z(dir, temp, member, password, workers, level, progress); err != nil {
			return err
		}
	} else {
		// Ключи кодировщика зависят от формата, уровня и шифрования.
		args := []string{"a", "-t" + format[1:], fmt.Sprintf("-mx=%d", level), "-snl", sevenzip.ThreadOption(workers)}
		args = append(args, "-mcu=on")
		if progress {
			args = append(args, "-bsp1", "-bso0")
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
	return publish.Move(temp, target)
}
