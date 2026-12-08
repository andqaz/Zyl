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
)

func desktopJob(args []string) error {
	if len(args) < 2 {
		return fmt.Errorf("desktop-job: missing input")
	}
	mode, source := args[0], args[1]
	if !(mode == "catalog" && len(args) == 2 || (mode == "pack" || mode == "extract") && len(args) == 3) {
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
	if mode != "catalog" {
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
		command = append(command, "--", source, candidate)
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	child := exec.Command(exe, command...)
	child.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	child.Stdout, child.Stderr = os.Stdout, os.Stderr
	child.Stdin = strings.NewReader(secret + "\n" + secret + "\n")
	if mode == "catalog" {
		child.Stdin = strings.NewReader(secret)
	}
	if err = child.Start(); err != nil {
		return err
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
	case "pack":
		return publish.Move(candidate, args[2])
	case "extract":
		return publishSmart(candidate, args[2], true)
	}
	return nil
}
