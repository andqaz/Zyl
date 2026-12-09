//go:build !windows

// На Unix используем системный канал для обмена TAR с нативным кодеком XZ и BZip2.
package tarstream

import "os"

func codecPipe() (*os.File, *os.File, error) { return os.Pipe() }
