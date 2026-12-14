//go:build linux || darwin

// Выполняет очередь GTK и AppKit из явного JSON-плана. Для каждого задания
// запускает ядро отдельно и публикует готовый результат без перезаписи.
// Каталог отметок рядом с планом позволяет повторять только незавершённые задания.
package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"

	"zyl/internal/publish"
)

type queueTask struct {
	Operation string
	Source    string
	Output    string
}

func runQueue(path string) error {
	plan, err := os.Open(path)
	if err != nil {
		return err
	}
	defer plan.Close()
	if err = syscall.Flock(int(plan.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		return err
	}
	const maxPlan = 4 << 20
	raw, err := io.ReadAll(io.LimitReader(plan, maxPlan+1))
	if err != nil {
		return err
	}
	if len(raw) > maxPlan {
		return fmt.Errorf("queue exceeds %d bytes", maxPlan)
	}
	var tasks []queueTask
	decoder := json.NewDecoder(bytes.NewReader(raw))
	decoder.DisallowUnknownFields()
	if err = decoder.Decode(&tasks); err != nil {
		return err
	}
	if len(tasks) == 0 || decoder.Decode(new(json.RawMessage)) != io.EOF {
		return errors.New("invalid queue")
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	state := path + ".done"
	if err = os.Mkdir(state, 0700); err != nil && !errors.Is(err, os.ErrExist) {
		return err
	}
	info, err := os.Lstat(state)
	if err != nil {
		return err
	}
	if !info.IsDir() {
		return errors.New("invalid queue state")
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	// Закрытие входного канала означает отмену, как и в одиночной операции.
	go func() { _, _ = io.Copy(io.Discard, os.Stdin); cancel() }()
	failed := 0
	for i, t := range tasks {
		if err = ctx.Err(); err != nil {
			return err
		}
		encoded, err := json.Marshal(t)
		if err != nil {
			return err
		}
		marker := filepath.Join(state, fmt.Sprintf("%x", sha256.Sum256(encoded)))
		if _, err = os.Lstat(marker); err == nil {
			fmt.Println("SKIP", i)
			continue
		} else if !errors.Is(err, os.ErrNotExist) {
			return err
		}
		if err = t.execute(ctx, exe); err != nil {
			failed++
			fmt.Fprintf(os.Stderr, "FAILED %d: %v\n", i, err)
			continue
		}
		if err = os.Mkdir(marker, 0700); err != nil {
			return err
		}
		fmt.Println("DONE", i)
	}
	if failed != 0 {
		return fmt.Errorf("%d queue tasks failed", failed)
	}
	return nil
}

func (t queueTask) execute(ctx context.Context, exe string) error {
	if !filepath.IsAbs(t.Source) || !filepath.IsAbs(t.Output) {
		return errors.New("absolute paths required")
	}
	if _, err := os.Lstat(t.Output); err == nil {
		return os.ErrExist
	} else if !errors.Is(err, os.ErrNotExist) {
		return err
	}
	source, err := filepath.EvalSymlinks(t.Source)
	if err != nil {
		return err
	}
	parent, err := filepath.EvalSymlinks(filepath.Dir(t.Output))
	if err != nil {
		return err
	}
	if rel, err := filepath.Rel(source, parent); err != nil || filepath.IsLocal(rel) {
		return errors.New("destination inside source")
	}
	tmp, err := os.MkdirTemp(parent, ".zyl-queue-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(tmp)
	run := func(args ...string) error {
		cmd := exec.CommandContext(ctx, exe, args...)
		cmd.Stdout, cmd.Stderr = os.Stdout, os.Stderr
		cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
		cmd.Cancel = func() error { return syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL) }
		return cmd.Run()
	}
	candidate := filepath.Join(tmp, "result")
	switch t.Operation {
	case "convert", "pack":
		ext := strings.ToLower(outputSuffix(t.Output))
		if ext != ".zip" && ext != ".7z" {
			return errors.New("expected ZIP or 7z output")
		}
		if t.Operation == "convert" {
			dir := filepath.Join(tmp, "input")
			if err = run("extract", "--", source, dir); err != nil {
				return err
			}
			source = dir
		}
		candidate += ext
		err = run("pack", "-verify", "--", source, candidate)
	case "extract":
		err = run("extract", "--", source, candidate)
	default:
		return errors.New("unknown queue operation")
	}
	if err != nil {
		return err
	}
	if err = ctx.Err(); err != nil {
		return err
	}
	return publish.Move(candidate, t.Output)
}
