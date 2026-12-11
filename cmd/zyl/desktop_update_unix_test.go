//go:build darwin || linux

// Проверяет выбор пакета по системе и архитектуре, согласие на конкретную
// версию, контроль длины и дайджеста до публикации файла.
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
	"testing"
)

type updateTransport func(*http.Request) (*http.Response, error)

func (f updateTransport) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }
func TestPlatformUpdate(t *testing.T) {
	data := []byte("platform installer")
	name := platformAsset("1.2.9")
	asset := releaseAsset{Name: name, Size: int64(len(data)), URL: releaseBase + "v1.2.9/" + name, Digest: fmt.Sprintf("sha256:%x", sha256.Sum256(data))}
	release := unixRelease{Tag: "v1.2.9", Assets: []releaseAsset{asset}}
	for _, tag := range []string{"v1.2.8", "v1.0.5", "v1.2.9-rc1", "v1.2.9/other", "v1.02.0"} {
		if newerRelease(tag) {
			t.Fatal(tag)
		}
	}
	for _, mode := range []string{"valid", "corrupt", "short", "changed", "foreign"} {
		t.Run(mode, func(t *testing.T) {
			r := release
			r.Assets = []releaseAsset{asset}
			if mode == "foreign" {
				r.Assets[0].URL = "https://example.invalid/bad"
			}
			client := &http.Client{Transport: updateTransport(func(req *http.Request) (*http.Response, error) {
				var body []byte
				switch req.URL.String() {
				case "https://api.github.com/repos/andqaz/Zyl/releases/latest":
					body, _ = json.Marshal(r)
				case asset.URL:
					body = append([]byte(nil), data...)
					if mode == "corrupt" {
						body[0] ^= 1
					}
					if mode == "short" {
						body = body[1:]
					}
				default:
					t.Fatal(req.URL)
				}
				return &http.Response{StatusCode: 200, Body: io.NopCloser(bytes.NewReader(body))}, nil
			})}
			target := filepath.Join(t.TempDir(), name)
			tag := release.Tag
			if mode == "changed" {
				tag = "v1.2.10"
			}
			err := fetchUpdate(client, []string{tag, target})
			if mode == "valid" {
				if err != nil {
					t.Fatal(err)
				}
				actual, err := os.ReadFile(target)
				if err != nil || !bytes.Equal(actual, data) {
					t.Fatal("download")
				}
			} else if err == nil {
				t.Fatal("unverified update accepted")
			}
		})
	}
}
