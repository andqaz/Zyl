//go:build linux || darwin

// Выбирает пакет строго для текущей ОС и архитектуры. Согласованная версия,
// длина и SHA-256 проверяются до передачи файла системному установщику.
package main

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"runtime"
	"strconv"
	"strings"
	"time"
)

const unixVersion = "1.2.5"
const releaseBase = "https://github.com/andqaz/Zyl/releases/download/"

type releaseAsset struct {
	Name   string
	Size   int64
	Digest string
	URL    string `json:"browser_download_url"`
}
type unixRelease struct {
	Tag               string `json:"tag_name"`
	Draft, Prerelease bool
	Assets            []releaseAsset
}

func newerRelease(tag string) bool {
	parts := strings.Split(strings.TrimPrefix(tag, "v"), ".")
	current := strings.Split(unixVersion, ".")
	if len(parts) != 3 || !strings.HasPrefix(tag, "v") {
		return false
	}
	var result int
	for i, s := range parts {
		n, err := strconv.Atoi(s)
		if err != nil || n < 0 || strconv.Itoa(n) != s {
			return false
		}
		old, _ := strconv.Atoi(current[i])
		if result == 0 {
			result = n - old
		}
	}
	return result > 0
}
func platformAsset(version string) string {
	platform, ext := "linux", ".deb"
	if runtime.GOOS == "darwin" {
		platform, ext = "macOS", ".dmg"
	}
	return "Zyl-" + version + "-" + platform + "-" + runtime.GOARCH + ext
}
func chooseUpdate(r unixRelease) (releaseAsset, error) {
	if r.Draft || r.Prerelease || !newerRelease(r.Tag) {
		return releaseAsset{}, nil
	}
	name := platformAsset(strings.TrimPrefix(r.Tag, "v"))
	for _, a := range r.Assets {
		if a.Name != name {
			continue
		}
		digest, err := hex.DecodeString(strings.TrimPrefix(a.Digest, "sha256:"))
		if err != nil || !strings.HasPrefix(a.Digest, "sha256:") || len(digest) != 32 || a.Size < 1 || a.Size > 1<<29 || a.URL != releaseBase+r.Tag+"/"+name {
			return releaseAsset{}, fmt.Errorf("invalid release metadata")
		}
		return a, nil
	}
	return releaseAsset{}, fmt.Errorf("release package unavailable for %s/%s", runtime.GOOS, runtime.GOARCH)
}
func updateWorker(args []string) error {
	return fetchUpdate(&http.Client{Timeout: 90 * time.Second}, args)
}

func fetchUpdate(client *http.Client, args []string) error {
	release, asset, err := latestAsset(client)
	if err != nil {
		return err
	}
	if len(args) == 0 {
		if asset.Name != "" {
			fmt.Printf("%s %s", release.Tag, asset.Digest)
		}
		return nil
	}
	if len(args) != 2 || asset.Name == "" || release.Tag != args[0] {
		return fmt.Errorf("release changed")
	}
	return downloadAsset(client, asset, args[1], nil)
}

func latestAsset(client *http.Client) (unixRelease, releaseAsset, error) {
	var release unixRelease
	r, err := client.Get("https://api.github.com/repos/andqaz/Zyl/releases/latest")
	if err != nil {
		return release, releaseAsset{}, err
	}
	defer r.Body.Close()
	if r.StatusCode != 200 {
		return release, releaseAsset{}, fmt.Errorf("GitHub HTTP %d", r.StatusCode)
	}
	if err = json.NewDecoder(io.LimitReader(r.Body, 2<<20)).Decode(&release); err != nil {
		return release, releaseAsset{}, err
	}
	asset, err := chooseUpdate(release)
	if err != nil {
		return release, releaseAsset{}, err
	}
	return release, asset, nil
}

func downloadAsset(client *http.Client, asset releaseAsset, target string, work *os.File) error {
	response, err := client.Get(asset.URL)
	if err != nil {
		return err
	}
	defer response.Body.Close()
	if response.StatusCode != 200 {
		return fmt.Errorf("download HTTP %d", response.StatusCode)
	}
	f, err := os.OpenFile(target, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if err != nil {
		return err
	}
	hash := sha256.New()
	var source io.Reader = response.Body
	if work != nil {
		source = idleReader{source, work}
	}
	n, err := io.Copy(io.MultiWriter(f, hash), io.LimitReader(source, asset.Size+1))
	closeErr := f.Close()
	if err != nil {
		return err
	}
	if closeErr != nil {
		return closeErr
	}
	if n != asset.Size || asset.Digest != "sha256:"+hex.EncodeToString(hash.Sum(nil)) {
		return fmt.Errorf("package verification failed")
	}
	return nil
}
