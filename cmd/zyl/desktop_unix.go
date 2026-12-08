//go:build linux || darwin

// Посредник нативных окон GTK и AppKit. Канал ввода принадлежит окну:
// первая строка передаёт пароль, закрытие канала отменяет работу всего дерева.
// Временные файлы создаются на целевом томе и удаляются также при отмене.
package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"zyl/internal/publish"
	"zyl/internal/sevenzip"
)

func desktopJob(args []string) error {
	if len(args) == 4 && args[0] == "build-batch" {
		return buildBatch(args[1], args[2], args[3])
	}
	if len(args) < 2 {
		return fmt.Errorf("desktop-job: missing input")
	}
	mode, source := args[0], args[1]
	arity := map[string]int{"batch": 3, "catalog": 2, "test": 2, "pack": 3, "extract": 3, "save-entry": 4}
	if arity[mode] != len(args) {
		return fmt.Errorf("desktop-job: invalid arguments")
	}
	input := bufio.NewReader(os.Stdin)
	password, err := input.ReadSlice('\n')
	if err != nil {
		return fmt.Errorf("desktop-job: invalid input: %w", err)
	}
	secret := strings.TrimSuffix(string(password), "\n")
	var stage, candidate string
	command := []string{"catalog", "--", source}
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
		stage, err = os.MkdirTemp(filepath.Dir(dest), ".zyl-job-")
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		candidate = filepath.Join(stage, "result")
		command = []string{mode, "-progress"}
		if mode == "pack" {
			candidate += filepath.Ext(dest)
			if secret != "" {
				command = append(command, "-password")
			}
		}
		if mode == "save-entry" {
			command = []string{"read", "--", source, args[3]}
		} else {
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
	if mode == "test" {
		exe, err = sevenzip.Decoder()
		if err != nil {
			return err
		}
		command = []string{"t", "-bsp1", "-bso0", "--", source}
	}
	child := exec.Command(exe, command...)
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
	go func() { _, _ = io.Copy(io.Discard, input); close(stopped) }()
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
	case "pack":
		return publish.Move(candidate, args[2])
	case "extract":
		return publishSmart(candidate, args[2], true)
	}
	return nil
}
