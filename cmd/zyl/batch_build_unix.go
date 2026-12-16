//go:build darwin || linux

// Готовит отдельный архив на томе оригинала. Кодек наследует группу процесса
// задания, поэтому отмена останавливает и проверку, и обновление solid-блоков.
package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"zyl/internal/diskimage"
	"zyl/internal/sevenzip"
	"zyl/internal/zipname"
)

func copyBatchFile(from, to string) error {
	in, err := os.Open(from)
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.OpenFile(to, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return err
	}
	_, err = io.Copy(out, in)
	closeErr := out.Close()
	if err != nil {
		return err
	}
	return closeErr
}

func buildBatch(source, candidate, manifest string) error {
	if ext := strings.ToLower(filepath.Ext(source)); ext == ".rar" || ext == ".cab" || diskimage.Readable(source) {
		return fmt.Errorf("%s: архив доступен только для чтения", strings.ToUpper(ext[1:]))
	}
	password, err := bufio.NewReader(os.Stdin).ReadString('\n')
	if err != nil {
		return err
	}
	password = strings.TrimSuffix(password, "\n")
	plan, err := planBatch(source, manifest, password)
	if err != nil {
		return err
	}
	if plan.encrypted && password == "" {
		return fmt.Errorf("password required")
	}
	engine, err := sevenzip.Decoder()
	if err != nil {
		return err
	}
	root := filepath.Join(filepath.Dir(candidate), "inputs")
	if err = os.Mkdir(root, 0700); err != nil {
		return err
	}
	// Границы этапов отражают выполненные операции; внутри этапа используем процент 7zz.
	run := func(lo, hi int, args ...string) error {
		cmd := exec.Command(engine, append([]string{args[0], "-bsp1", "-bso0", "-spd", "-ssc"}, args[1:]...)...)
		cmd.Dir = root
		cmd.Stderr = os.Stderr
		cmd.Stdin = strings.NewReader(strings.Repeat(password+"\n", 4))
		pipe, err := cmd.StdoutPipe()
		if err != nil {
			return err
		}
		if err = cmd.Start(); err != nil {
			return err
		}
		fmt.Printf("PROGRESS %d\n", lo)
		reader := bufio.NewReader(pipe)
		var num int
		digit := false
		last := lo
		for {
			b, err := reader.ReadByte()
			if err != nil {
				break
			}
			if b >= '0' && b <= '9' {
				num = (num*10 + int(b-'0')) % 10000
				digit = true
				continue
			}
			if b == '%' && digit && num <= 100 {
				v := lo + (hi-lo)*num/100
				if v > last {
					fmt.Printf("PROGRESS %d\n", v)
					last = v
				}
			}
			num = 0
			digit = false
		}
		if err = cmd.Wait(); err != nil {
			return fmt.Errorf("7zz %s: %w", args[0], err)
		}
		fmt.Printf("PROGRESS %d\n", hi)
		return nil
	}
	if err = run(0, 15, "t", "--", source); err != nil {
		return err
	}
	if err = copyBatchFile(source, candidate); err != nil {
		return err
	}
	var remove, rename, copies []string
	inputs := false
	for _, e := range plan.edits {
		switch e.Op {
		case "delete":
			remove = append(remove, e.Name)
		case "rename":
			rename = append(rename, e.Name, e.Target)
		case "copy":
			copies = append(copies, e.Name)
		case "file", "folder":
			dst := filepath.Join(root, filepath.FromSlash(e.Name))
			if err = os.MkdirAll(filepath.Dir(dst), 0700); err != nil {
				return err
			}
			if e.Op == "file" {
				var f *os.File
				f, err = os.OpenFile(dst, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
				if err == nil {
					err = f.Close()
				}
			} else {
				err = os.Mkdir(dst, 0700)
			}
			if err != nil {
				return err
			}
			inputs = true
		default:
			dst := filepath.Join(root, filepath.FromSlash(e.Name))
			if err = os.MkdirAll(filepath.Dir(dst), 0700); err != nil {
				return err
			}
			if plan.expected[e.Name].Directory {
				err = os.CopyFS(dst, os.DirFS(e.Target))
			} else {
				err = copyBatchFile(e.Target, dst)
			}
			if err != nil {
				return err
			}
			inputs = true
		}
	}
	opts := []string{}
	if strings.EqualFold(filepath.Ext(source), ".zip") {
		cp := os.Getenv("ZYL_ENCODING")
		if cp == "" || cp == "0" {
			detected, err := zipname.DetectFile(source)
			if err != nil {
				return err
			}
			cp = strconv.FormatUint(uint64(detected), 10)
		}
		if cp != "0" {
			opts = append(opts, "-mcp="+cp)
		}
	}
	if len(copies) != 0 {
		// Один проход декодера для всего выделения, включая solid-блоки.
		stage := filepath.Join(filepath.Dir(candidate), "copies")
		if err = os.Mkdir(stage, 0700); err != nil {
			return err
		}
		list := filepath.Join(filepath.Dir(candidate), "members")
		if err = os.WriteFile(list, []byte(strings.Join(copies, "\n")+"\n"), 0600); err != nil {
			return err
		}
		args := append([]string{"x", "-y", "-aos", "-scsUTF-8", "-i@" + list, "-o" + stage}, opts...)
		if err = run(15, 20, append(args, "--", source)...); err != nil {
			return err
		}
		if err = stageCopies(plan, stage, root); err != nil {
			return err
		}
		inputs = true
	}
	if password != "" {
		opts = append(opts, "-p")
		if strings.EqualFold(filepath.Ext(source), ".7z") {
			opts = append(opts, "-mhe=on")
		} else {
			opts = append(opts, "-mem=AES256")
		}
	}
	change := func(lo, hi int, op string, extra, names []string) error {
		args := append([]string{op}, opts...)
		args = append(args, extra...)
		if op == "rn" || op == "d" {
			list := filepath.Join(filepath.Dir(candidate), op+".txt")
			if err := os.WriteFile(list, []byte(strings.Join(names, "\n")+"\n"), 0600); err != nil {
				return err
			}
			return run(lo, hi, append(args, "-scsUTF-8", candidate, "@"+list)...)
		}
		args = append(args, "--", candidate)
		return run(lo, hi, append(args, names...)...)
	}
	if len(remove) > 0 {
		if err = change(20, 35, "d", nil, remove); err != nil {
			return err
		}
	}
	if len(rename) > 0 {
		if err = change(35, 50, "rn", nil, rename); err != nil {
			return err
		}
	}
	if inputs {
		if err = change(50, 85, "u", []string{"-up1q1r2x2y2z2w2"}, []string{"."}); err != nil {
			return err
		}
	}
	if err = run(85, 98, "t", "--", candidate); err != nil {
		return err
	}
	actual, err := batchCatalog(candidate, password)
	if err != nil {
		return err
	}
	for n, want := range plan.expected {
		got, ok := actual[n]
		if !ok || got.Size != want.Size || got.Directory != want.Directory || (strings.EqualFold(filepath.Ext(source), ".zip") && got.Encrypted != want.Encrypted) {
			return fmt.Errorf("verification failed: %q", n)
		}
		delete(actual, n)
	}
	for n, row := range actual {
		if !row.Directory {
			return fmt.Errorf("unexpected file: %q", n)
		}
		parent := false
		for expected := range plan.expected {
			if strings.HasPrefix(expected, n+"/") {
				parent = true
				break
			}
		}
		if !parent {
			return fmt.Errorf("unexpected directory: %q", n)
		}
	}
	return nil
}
