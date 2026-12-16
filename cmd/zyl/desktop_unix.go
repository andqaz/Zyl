//go:build linux || darwin

// Посредник нативных окон GTK и AppKit. Канал ввода принадлежит окну:
// первая строка передаёт пароль, закрытие канала отменяет работу всего дерева.
// Временные файлы создаются на целевом томе и удаляются также при отмене.
package main

import (
	"bufio"
	"errors"
	"fmt"
	"io"

	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
	"zyl/internal/volumes"
)

func desktopJob(args []string) error {
	if len(args) == 2 && args[0] == "queue" {
		return runQueue(args[1])
	}
	if (len(args) == 3 || len(args) == 4 && args[3] == "manual") && args[0] == "background-update" {
		return backgroundUpdate(args[1], args[2], len(args) == 4)
	}
	if len(args) == 4 && args[0] == "stream-selection" {
		return selectStream(args[1], args[2], args[3])
	}
	if len(args) > 0 && args[0] == "install-mac" {
		return installMacUpdate(args[1:])
	}
	if len(args) > 0 && args[0] == "fetch-release" {
		return updateWorker(args[1:])
	}
	if len(args) == 3 && args[0] == "convert-file" {
		return convertDesktopArchive(args[1], args[2])
	}
	if len(args) == 3 && args[0] == "build-multi" {
		return packSelection(args[1], args[2])
	}
	if len(args) == 4 && args[0] == "build-batch" {
		return buildBatch(args[1], args[2], args[3])
	}
	if len(args) < 2 {
		return fmt.Errorf("desktop-job: missing input")
	}
	mode, source := args[0], args[1]
	arity := map[string]int{
		"convert": 3, "manifest": 3, "audit": 3, "compare": 4, "sync": 4,
		"hash": 3, "repair": 3, "pack-list": 3, "selection": 4, "export": 4, "update-info": 2, "update-download": 3, "batch": 3, "catalog": 2, "test": 2, "pack": 3, "extract": 3, "save-entry": 4, "nested": 4,
	}
	if arity[mode] != len(args) {
		return fmt.Errorf("desktop-job: invalid arguments")
	}
	input := bufio.NewReader(os.Stdin)
	password, err := input.ReadSlice('\n')
	if err != nil {
		return fmt.Errorf("desktop-job: invalid input: %w", err)
	}
	secret := strings.TrimSuffix(string(password), "\n")
	// 7zz ищет соседние тома только при запуске с первой части серии.
	if mode == "selection" || mode == "export" || mode == "test" {
		if base, split := volumes.Base(source); split {
			if _, err := os.Lstat(source); err != nil {
				return err
			}
			source = base + ".001"
		}
	}
	var stage, candidate, volume string
	cp := "0"
	var kind string
	if mode == "compare" || mode == "selection" || mode == "export" || mode == "test" || mode == "extract" || mode == "catalog" || mode == "save-entry" || mode == "nested" {
		// У второго и следующих томов нет заголовка формата. Имя серии
		// определяет поддержку кодовой страницы так же, как в каталоге.
		if base, split := volumes.Base(source); split {
			kind = strings.ToLower(filepath.Ext(base))
		} else {
			kind = tarstream.Detect(source)
		}
	}
	if kind == ".zip" {
		cp = envDefault("ZYL_ENCODING", "0")
	}
	command := []string{"catalog", "-cp", cp, "--", source}
	// Старые клиенты GTK не умеют отвечать на ZYL_LINKS.
	reportLinks := (runtime.GOOS == "darwin" || os.Getenv("ZYL_REPORT_LINKS") == "1") &&
		mode == "extract" && (kind == ".zip" || kind == ".7z")
	var original *os.File
	var snapshot os.FileInfo
	if mode == "batch" {
		original, err = os.Open(source)
		if err != nil {
			return err
		}
		defer original.Close()
		if err = syscall.Flock(int(original.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
			return err
		}
		snapshot, err = original.Stat()
		if err != nil {
			return err
		}
		stage, err = os.MkdirTemp(filepath.Dir(source), ".zyl-job-")
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		candidate = filepath.Join(stage, "archive"+filepath.Ext(source))
		command = []string{"desktop-job", "build-batch", source, candidate, args[2]}
	} else if mode == "compare" {
		command = []string{"compare", "-cp", cp, "-plan", filepath.Join(args[3], "plan")}
		if secret != "" {
			command = append(command, "-password")
		}
		command = append(command, "--", source, args[2])
	} else if mode == "audit" {
		command = []string{"hash", "-compare", args[2], "--", source}
	} else if mode == "hash" {
		command = []string{"hash", "-algo", args[2], "--", source}
	} else if len(args) >= 3 {
		dest := args[2]
		parent := filepath.Dir(dest)
		if mode == "selection" {
			parent = dest
		}
		stage, err = os.MkdirTemp(parent, ".zyl-job-")
		switch mode {
		case "extract", "selection", "pack", "pack-list", "repair":
			if errors.Is(err, os.ErrPermission) || errors.Is(err, syscall.EROFS) {
				return fmt.Errorf("ZYL_DESTINATION_DENIED %w", err)
			}
		}
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		candidate = filepath.Join(stage, "result")
		command = []string{mode, "-progress"}
		if mode == "repair" {
			candidate += ".zip"
		}
		if mode == "pack" {
			command = desktopPackArgs(secret != "")
			candidate += outputSuffix(dest)
			if secret != "" {
				command = append(command, "-password")
			}
		}
		if mode == "convert" {
			candidate += outputSuffix(dest)
			command = []string{"desktop-job", "convert-file", source, candidate}
		} else if mode == "manifest" {
			command = []string{"hash", "-create-manifest", "--", source}
		} else if mode == "sync" {
			folder, readErr := os.ReadFile(filepath.Join(args[3], "folder"))
			if readErr != nil {
				return readErr
			}
			candidate += ".zip"
			command = []string{"update-zip", source, string(folder), filepath.Join(args[3], "plan"), filepath.Join(args[3], "selection"), candidate}
		} else if mode == "save-entry" || mode == "nested" {
			command = []string{"read", "-cp", cp, "--", source, args[3]}
		} else {
			if mode == "extract" {
				command = append(command, "-cp", cp, "-j", envDefault("ZYL_EXTRACT_THREADS", "0"))
				if reportLinks {
					command = append(command, "-report-absolute-links")
				}
			}
			if mode == "extract" && secret != "" {
				command = append(command, "-native")
			}
			command = append(command, "--", source, candidate)
		}
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	stream := tarstream.Format(kind) != "" || tarstream.SingleFormat(kind) != ""
	if stream && (mode == "selection" || mode == "export") {
		command = []string{"desktop-job", "stream-selection", source, candidate, args[3]}
	} else if mode == "selection" || mode == "export" {
		exe, err = sevenzip.Decoder()
		if err != nil {
			return err
		}
		volume, err = dmgVolume(source)
		if err != nil {
			return err
		}
		command, err = selectionCommand(source, candidate, args[3], stage, cp, volume)
		if err != nil {
			return err
		}
	}
	if mode == "test" && stream {
		command = []string{"check-stream", "--", source}
	} else if mode == "test" {
		exe, err = sevenzip.Decoder()
		if err != nil {
			return err
		}
		command = []string{"t", "-bsp1", "-bso0", "--", source}
	}
	if mode == "pack-list" {
		candidate += outputSuffix(args[2])
		command = []string{"desktop-job", "build-multi", source, candidate}
	}
	if mode == "update-info" {
		command = []string{"desktop-job", "fetch-release"}
	}
	if mode == "update-download" {
		command = []string{"desktop-job", "fetch-release", source, candidate}
	}
	child := exec.Command(exe, command...)
	var links *os.File
	if reportLinks {
		// Отдельный канал не смешивает отчёт с именами файлов и прогрессом.
		var writer *os.File
		links, writer, err = os.Pipe()
		if err != nil {
			return err
		}
		defer links.Close()
		child.ExtraFiles = []*os.File{writer}
	}
	if mode == "pack-list" && secret != "" {
		child.Env = append(os.Environ(), "ZYL_MULTI_ENCRYPT=1")
	}
	child.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	child.Stdout, child.Stderr = os.Stdout, os.Stderr
	child.Stdin = strings.NewReader(secret + "\n" + secret + "\n")
	verifyProtected := (mode == "pack" || mode == "pack-list") && secret != "" && os.Getenv("ZYL_MAC_VERIFY") == "1"
	if mode == "catalog" {
		if runtime.GOOS == "darwin" {
			child.Env = append(os.Environ(), "ZYL_APPKIT_CATALOG=1")
		}
		child.Stdin = strings.NewReader(secret)
	}
	var memberFile *os.File
	if mode == "save-entry" || mode == "nested" || mode == "manifest" {
		memberFile, err = os.OpenFile(candidate, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
		if err != nil {
			return err
		}
		child.Stdout = memberFile
		if mode == "nested" {
			child.Stdout = &nestedOutput{file: memberFile, remaining: 256 << 20}
		}
	}
	err = child.Start()
	if links != nil {
		child.ExtraFiles[0].Close()
	}
	if err != nil {
		if memberFile != nil {
			memberFile.Close()
		}
		return err
	}
	if memberFile != nil {
		defer memberFile.Close()
	}
	stopped := make(chan struct{})
	answers := make(chan string, 8)
	control := make(chan string, 4)
	codecDone := make(chan struct{})
	go func() {
		defer close(stopped)
		scanner := bufio.NewScanner(input)
		for scanner.Scan() {
			if scanner.Text() == "PAUSE" || scanner.Text() == "RESUME" {
				select {
				case control <- scanner.Text():
				case <-codecDone:
				}
				continue
			}
			select {
			case answers <- scanner.Text():
			default:
				return
			}
		}
	}()
	finished := make(chan error, 1)
	go func() { finished <- child.Wait() }()
	// Останавливаем только группу кодека. Посредник продолжает читать
	// команды, поэтому закрытие канала отменяет и приостановленную задачу.
waitCodec:
	for {
		select {
		case <-stopped:
			_ = syscall.Kill(-child.Process.Pid, syscall.SIGKILL)
			<-finished
			return fmt.Errorf("cancelled")
		case command := <-control:
			signal := syscall.SIGSTOP
			if command == "RESUME" {
				signal = syscall.SIGCONT
			}
			if err := syscall.Kill(-child.Process.Pid, signal); err != nil {
				fmt.Println("ZYL_STATE ERROR")
			} else {
				fmt.Println("ZYL_STATE", command)
			}
		case err = <-finished:
			if err != nil {
				return err
			}
			if verifyProtected {
				// Кодек буферизует stdin при записи. Для проверки нужен отдельный
				// канал с паролем, под тем же управлением паузой и отменой.
				verifyProtected = false
				decoder, err := sevenzip.Decoder()
				if err != nil {
					return err
				}
				child = exec.Command(decoder, "t", "-bso0", "-bsp0", "--", candidate)
				child.Stdin = strings.NewReader(secret + "\n")
				child.Stderr = os.Stderr
				child.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
				if err := child.Start(); err != nil {
					return err
				}
				go func() { finished <- child.Wait() }()
				continue
			}
			close(codecDone)
			break waitCodec
		}
	}
	if (runtime.GOOS == "darwin" || os.Getenv("ZYL_GTK4") == "1") && (mode == "extract" || mode == "selection") {
		fmt.Println("ZYL_STATE FINAL")
	}
	if links != nil {
		var count int
		if _, err := fmt.Fscan(links, &count); err != nil && !errors.Is(err, io.EOF) {
			return err
		}
		if count > 0 {
			fmt.Println("ZYL_LINKS", count)
			select {
			case <-stopped:
				return fmt.Errorf("cancelled")
			case answer := <-answers:
				if answer != "ConflictSkip" {
					return fmt.Errorf("cancelled")
				}
			}
		}
	}
	switch mode {
	case "batch":
		select {
		case <-stopped:
			return fmt.Errorf("cancelled")
		default:
		}
		current, err := os.Lstat(source)
		if err != nil {
			return err
		}
		if !os.SameFile(snapshot, current) || snapshot.Size() != current.Size() || snapshot.ModTime() != current.ModTime() {
			return fmt.Errorf("archive changed during save")
		}
		if err = os.Chmod(candidate, snapshot.Mode().Perm()); err != nil {
			return err
		}
		if err = os.Rename(candidate, source); err != nil {
			return err
		}
		fmt.Println("PROGRESS 100")
		return nil
	case "save-entry", "nested", "manifest":
		if err = memberFile.Sync(); err != nil {
			return err
		}
		return publish.Move(candidate, args[2])
	case "pack", "pack-list":
		return publishDesktopArchive(candidate, args[2], stopped)
	case "update-download", "repair", "convert", "sync":
		return publish.Move(candidate, args[2])
	case "export":
		candidate, err = volumeOutput(candidate, volume)
		if err != nil {
			return err
		}
		dir, err := exportPrefix(args[3])
		if err != nil {
			return err
		}
		return publish.Move(filepath.Join(candidate, dir), args[2])
	case "selection", "extract":
		candidate, err = volumeOutput(candidate, volume)
		if err != nil {
			return err
		}
		return mergeExtract(candidate, args[2], source, mode == "selection", answers, stopped)
	}
	return nil
}
