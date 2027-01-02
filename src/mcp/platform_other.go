//go:build !windows

package main

import (
	"context"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"time"
)

func defaultStateRoot() string {
	home, _ := os.UserHomeDir()
	if runtime.GOOS == "darwin" {
		return filepath.Join(home, "Library", "Preferences", "Muxora", "Muxora", "State")
	}
	if xdg := os.Getenv("XDG_STATE_HOME"); strings.HasPrefix(xdg, "/") {
		return filepath.Join(xdg, "Muxora", "Muxora")
	}
	return filepath.Join(home, ".local", "state", "Muxora", "Muxora")
}

func muxoraExecutable(dir string) string {
	return filepath.Join(dir, "muxora")
}

func pipePath(name string) string {
	if strings.HasPrefix(name, "/") {
		return name
	}
	return filepath.Join(filepath.Clean(os.TempDir()), name)
}

func dialPipe(ctx context.Context, name string) (net.Conn, error) {
	var d net.Dialer
	return d.DialContext(ctx, "unix", pipePath(name))
}

func pipeExists(name string) bool {
	c, err := net.DialTimeout("unix", pipePath(name), 200*time.Millisecond)
	if err != nil {
		return false
	}
	_ = c.Close()
	return true
}

func startDesktop(path string, args []string) error {
	cmd := exec.Command(path, args...)
	if err := cmd.Start(); err != nil {
		return err
	}
	go func() { _ = cmd.Wait() }()
	return nil
}
