//go:build linux || darwin

// Посредник нативных окон GTK и AppKit. Канал ввода принадлежит окну:
// первая строка передаёт пароль, закрытие канала отменяет работу всего дерева.
// Временные файлы создаются на целевом томе и удаляются также при отмене.
package main

import (
	"bufio"
	"errors"
	"fmt"

	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
	"zyl/internal/tarstream"
)

func desktopJob(args []string) error {
	if len(args) == 2 && args[0] == "queue" {
		return runQueue(args[1])
	}
	if len(args) == 3 && args[0] == "background-update" {
		return backgroundUpdate(args[1], args[2])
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
	arity := map[string]int{"pack-list": 3, "selection": 4, "export": 4, "update-info": 2, "update-download": 3, "batch": 3, "catalog": 2, "test": 2, "pack": 3, "extract": 3, "save-entry": 4}
	if arity[mode] != len(args) {
		return fmt.Errorf("desktop-job: invalid arguments")
	}
	input := bufio.NewReader(os.Stdin)
	password, err := input.ReadSlice('\n')
	if err != nil {
		return fmt.Errorf("desktop-job: invalid input: %w", err)
	}
	secret := strings.TrimSuffix(string(password), "\n")
	var stage, candidate, volume string
	cp := "0"
	var kind string
	if mode == "selection" || mode == "export" || mode == "test" || mode == "extract" || mode == "catalog" || mode == "save-entry" {
		kind = tarstream.Detect(source)
	}
	if kind == ".zip" {
		cp = envDefault("ZYL_ENCODING", "0")
	}
	command := []string{"catalog", "-cp", cp, "--", source}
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
	} else if len(args) >= 3 {
		dest := args[2]
		parent := filepath.Dir(dest)
		if mode == "selection" {
			parent = dest
		}
		stage, err = os.MkdirTemp(parent, ".zyl-job-")
		if mode == "extract" && (errors.Is(err, os.ErrPermission) || errors.Is(err, syscall.EROFS)) {
			return fmt.Errorf("ZYL_DESTINATION_DENIED %w", err)
		}
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		candidate = filepath.Join(stage, "result")
		command = []string{mode, "-progress"}
		if mode == "pack" {
			command = append(command, "-level", envDefault("ZYL_LEVEL", "5"), "-j", envDefault("ZYL_PACK_THREADS", "0"))
			candidate += outputSuffix(dest)
			if secret != "" {
				command = append(command, "-password")
			}
		}
		if mode == "save-entry" {
			command = []string{"read", "-cp", cp, "--", source, args[3]}
		} else {
			if mode == "extract" {
				command = append(command, "-cp", cp, "-j", envDefault("ZYL_EXTRACT_THREADS", "0"))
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
	if mode == "pack-list" && secret != "" {
		child.Env = append(os.Environ(), "ZYL_MULTI_ENCRYPT=1")
	}
	child.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	child.Stdout, child.Stderr = os.Stdout, os.Stderr
	child.Stdin = strings.NewReader(secret + "\n" + secret + "\n")
	if mode == "catalog" {
		child.Stdin = strings.NewReader(secret)
	}
	var memberFile *os.File
	if mode == "save-entry" {
		memberFile, err = os.OpenFile(candidate, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
		if err != nil {
			return err
		}
		child.Stdout = memberFile
	}
	if err = child.Start(); err != nil {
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
	go func() {
		defer close(stopped)
		scanner := bufio.NewScanner(input)
		for scanner.Scan() {
			select {
			case answers <- scanner.Text():
			default:
				return
			}
		}
	}()
	finished := make(chan error, 1)
	go func() { finished <- child.Wait() }()
	select {
	case <-stopped:
		_ = syscall.Kill(-child.Process.Pid, syscall.SIGKILL)
		<-finished
		return fmt.Errorf("cancelled")
	case err = <-finished:
		if err != nil {
			return err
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
	case "save-entry":
		if err = memberFile.Sync(); err != nil {
			return err
		}
		return publish.Move(candidate, args[2])
	case "pack", "pack-list", "update-download":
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
