//go:build !linux && !darwin && !windows

// На остальных платформах каждое имя читается отдельно.
package fastzip

import "os"

func stableLinkID(_ *os.File, _ os.FileInfo) bool { return false }
