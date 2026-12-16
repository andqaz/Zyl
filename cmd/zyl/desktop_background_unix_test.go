//go:build linux || darwin

// Проверяет совместную работу загрузки, блокировки открытого окна и суточного
// интервала. HTTP-транспорт отдаёт фиксированный пакет с настоящим SHA-256.
package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"sync/atomic"
	"syscall"
	"testing"
	"time"
)

func TestBackgroundActivation(t *testing.T) {
	dir := t.TempDir()
	lease, err := os.Create(filepath.Join(dir, "activity"))
	if err != nil {
		t.Fatal(err)
	}
	defer lease.Close()
	if err = syscall.Flock(int(lease.Fd()), syscall.LOCK_SH); err != nil {
		t.Fatal(err)
	}
	payload := []byte("new version")
	name := platformAsset("1.8.1")
	release := unixRelease{Tag: "v1.8.1", Assets: []releaseAsset{{Name: name, Size: int64(len(payload)), Digest: fmt.Sprintf("sha256:%x", sha256.Sum256(payload)), URL: releaseBase + "v1.8.1/" + name}}}
	var requests, installs atomic.Int32
	client := &http.Client{Transport: updateTransport(func(r *http.Request) (*http.Response, error) {
		requests.Add(1)
		data := payload
		if r.URL.String() != release.Assets[0].URL {
			data, _ = json.Marshal(release)
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(bytes.NewReader(data))}, nil
	})}
	install := func(pkg, target, tag, digest string) error {
		data, err := os.ReadFile(pkg)
		if err != nil || !bytes.Equal(data, payload) || tag != release.Tag {
			return fmt.Errorf("unexpected staged package")
		}
		installs.Add(1)
		return nil
	}
	done := make(chan error, 1)
	go func() { done <- runBackgroundUpdate(client, dir, "", install) }()
	deadline := time.Now().Add(5 * time.Second)
	for {
		status, _ := os.ReadFile(filepath.Join(dir, "status"))
		if string(status) == "ready" {
			break
		}
		if time.Now().After(deadline) {
			t.Fatalf("state %q", status)
		}
		time.Sleep(10 * time.Millisecond)
	}
	if err := runBackgroundUpdate(client, dir, "", install); err != nil || installs.Load() != 0 {
		t.Fatal("activated while busy", err)
	}
	if err = syscall.Flock(int(lease.Fd()), syscall.LOCK_UN); err != nil {
		t.Fatal(err)
	}
	select {
	case err = <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("activation timed out")
	}
	if err = runBackgroundUpdate(client, dir, "", install); err != nil || requests.Load() != 2 || installs.Load() != 1 {
		t.Fatalf("requests=%d installs=%d err=%v", requests.Load(), installs.Load(), err)
	}
	if err = checkAndStageUpdate(client, dir, "", install, true); err != nil || requests.Load() != 4 || installs.Load() != 2 {
		t.Fatalf("manual check: requests=%d installs=%d err=%v", requests.Load(), installs.Load(), err)
	}
}
