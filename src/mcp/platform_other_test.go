//go:build !windows

package main

import (
	"net"
	"os"
	"testing"
)

func listenPipe(t *testing.T, name string) net.Listener {
	t.Helper()
	path := pipePath(name)
	_ = os.Remove(path)
	ln, err := net.Listen("unix", path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = os.Remove(path) })
	return ln
}

func runDesktopHelper(string, []string) int {
	return 2
}
