//go:build !linux && !darwin

// Командный протокол GTK и AppKit недоступен на остальных платформах.
package main

import "errors"

func desktopJob([]string) error { return errors.New("desktop-job requires Linux or macOS") }
