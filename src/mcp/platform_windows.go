//go:build windows

package main

import (
	"context"
	"errors"
	"net"
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"unsafe"

	"github.com/Microsoft/go-winio"
	"golang.org/x/sys/windows"
)

var procWaitNamedPipeW = windows.NewLazySystemDLL("kernel32.dll").NewProc("WaitNamedPipeW")

func defaultStateRoot() string {
	base, err := windows.KnownFolderPath(windows.FOLDERID_LocalAppData, windows.KF_FLAG_DONT_VERIFY)
	if err != nil || base == "" {
		base = os.Getenv("LOCALAPPDATA")
	}
	return filepath.Join(base, "Muxora", "Muxora", "State")
}

func muxoraExecutable(dir string) string {
	return filepath.Join(dir, "muxora.exe")
}

func pipePath(name string) string {
	if strings.HasPrefix(name, `\\.\pipe\`) {
		return name
	}
	return `\\.\pipe\` + name
}

func dialPipe(ctx context.Context, name string) (net.Conn, error) {
	return winio.DialPipeContext(ctx, pipePath(name))
}

func pipeExists(name string) bool {
	ptr, err := windows.UTF16PtrFromString(pipePath(name))
	if err != nil {
		return false
	}
	r, _, errno := procWaitNamedPipeW.Call(uintptr(unsafe.Pointer(ptr)), 1)
	return r != 0 || errors.Is(errno, windows.ERROR_SEM_TIMEOUT)
}

// startDesktop launches the program outside the caller's job object (by using
// the desktop shell as parent process) and with the user's clean token
// environment rather than the AI program's environment.
func startDesktop(path string, args []string) error {
	env := userEnviron()
	argv := append([]string{path}, args...)
	sys := &syscall.SysProcAttr{
		NoInheritHandles: true,
		CreationFlags:    windows.CREATE_NEW_PROCESS_GROUP | windows.CREATE_NO_WINDOW,
	}

	var shell windows.Handle
	if hwnd := windows.GetShellWindow(); hwnd != 0 {
		var shellPID uint32
		windows.GetWindowThreadProcessId(hwnd, &shellPID)
		if shellPID != 0 {
			if h, err := windows.OpenProcess(windows.PROCESS_CREATE_PROCESS, false, shellPID); err == nil {
				shell = h
				defer windows.CloseHandle(shell)
				sys.ParentProcess = syscall.Handle(shell)
			}
		}
	}

	// Zero file handles avoid DuplicateHandle into the shell process while
	// keeping len(Files) == 3 as syscall.StartProcess expects.
	attr := &syscall.ProcAttr{
		Env:   env,
		Files: make([]uintptr, 3),
		Sys:   sys,
	}
	_, h, err := syscall.StartProcess(path, argv, attr)
	if err != nil && sys.ParentProcess != 0 {
		sys.ParentProcess = 0
		_, h, err = syscall.StartProcess(path, argv, attr)
	}
	if err != nil {
		return err
	}
	_ = syscall.CloseHandle(syscall.Handle(h))
	return nil
}

func userEnviron() []string {
	var token windows.Token
	if err := windows.OpenProcessToken(windows.CurrentProcess(), windows.TOKEN_QUERY|windows.TOKEN_DUPLICATE, &token); err != nil {
		return os.Environ()
	}
	defer token.Close()
	env, err := token.Environ(false)
	if err != nil {
		return os.Environ()
	}
	return env
}
