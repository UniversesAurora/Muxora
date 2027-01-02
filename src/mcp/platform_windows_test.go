//go:build windows

package main

import (
	"crypto/rand"
	"io"
	"net"
	"os"
	"os/exec"
	"testing"
	"unsafe"

	"github.com/Microsoft/go-winio"
	"golang.org/x/sys/windows"
)

func listenPipe(t *testing.T, name string) net.Listener {
	t.Helper()
	ln, err := winio.ListenPipe(pipePath(name), nil)
	if err != nil {
		t.Fatal(err)
	}
	return ln
}

func createManualEvent(name string) (windows.Handle, error) {
	ptr, err := windows.UTF16PtrFromString(name)
	if err != nil {
		return 0, err
	}
	// CreateEvent returns a valid handle together with ERROR_ALREADY_EXISTS
	// when opening an existing named event.
	h, err := windows.CreateEvent(nil, 1, 0, ptr)
	if h == 0 {
		return 0, err
	}
	return h, nil
}

func runDesktopHelper(mode string, args []string) int {
	name := args[0]
	switch mode {
	case "-desktop-starter":
		_, _ = io.ReadAll(os.Stdin)
		exe, err := os.Executable()
		if err != nil {
			return 1
		}
		if err := startDesktop(exe, []string{"-desktop-child", name}); err != nil {
			return 1
		}
		_, _ = windows.WaitForSingleObject(windows.CurrentProcess(), windows.INFINITE)
		return 0
	case "-desktop-child":
		if os.Getenv("MUXORA_TEST_OF_AI_PROGRAM") != "" {
			return 1
		}
		runs, err := createManualEvent(name + "-runs")
		if err != nil {
			return 1
		}
		defer windows.CloseHandle(runs)
		asked, err := createManualEvent(name + "-asked")
		if err != nil {
			return 1
		}
		defer windows.CloseHandle(asked)
		answered, err := createManualEvent(name + "-answered")
		if err != nil {
			return 1
		}
		defer windows.CloseHandle(answered)

		_ = windows.SetEvent(runs)
		_, _ = windows.WaitForSingleObject(asked, 20_000)
		_ = windows.SetEvent(answered)
		return 0
	}
	return 2
}

func TestStartDesktopOutlivesJobWithUserEnvironment(t *testing.T) {
	if windows.GetShellWindow() == 0 {
		t.Skip("no desktop shell runs here")
	}

	name := "muxora-desktop-test-" + rand.Text()
	runs, err := createManualEvent(name + "-runs")
	if err != nil {
		t.Fatal(err)
	}
	defer windows.CloseHandle(runs)
	asked, err := createManualEvent(name + "-asked")
	if err != nil {
		t.Fatal(err)
	}
	defer windows.CloseHandle(asked)
	answered, err := createManualEvent(name + "-answered")
	if err != nil {
		t.Fatal(err)
	}
	defer windows.CloseHandle(answered)

	job, err := windows.CreateJobObject(nil, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer func() {
		_ = windows.TerminateJobObject(job, 1)
		_ = windows.CloseHandle(job)
	}()

	var limits windows.JOBOBJECT_EXTENDED_LIMIT_INFORMATION
	limits.BasicLimitInformation.LimitFlags = windows.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
	if _, err := windows.SetInformationJobObject(
		job,
		windows.JobObjectExtendedLimitInformation,
		uintptr(unsafe.Pointer(&limits)),
		uint32(unsafe.Sizeof(limits)),
	); err != nil {
		t.Fatal(err)
	}

	exe, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	starter := exec.Command(exe, "-desktop-starter", name)
	starter.Env = append(os.Environ(), "MUXORA_TEST_OF_AI_PROGRAM=1")
	stdin, err := starter.StdinPipe()
	if err != nil {
		t.Fatal(err)
	}
	if err := starter.Start(); err != nil {
		t.Fatal(err)
	}
	defer func() { _ = starter.Process.Kill() }()

	procHandle, err := windows.OpenProcess(windows.PROCESS_SET_QUOTA|windows.PROCESS_TERMINATE, false, uint32(starter.Process.Pid))
	if err != nil {
		t.Fatal(err)
	}
	err = windows.AssignProcessToJobObject(job, procHandle)
	_ = windows.CloseHandle(procHandle)
	if err != nil {
		t.Fatal(err)
	}
	// Release starter only after it belongs to the job object.
	_ = stdin.Close()

	if status, err := windows.WaitForSingleObject(runs, 10_000); err != nil || status != windows.WAIT_OBJECT_0 {
		t.Fatalf("desktop child did not start with clean user environment: status=%d err=%v", status, err)
	}

	if err := windows.TerminateJobObject(job, 1); err != nil {
		t.Fatal(err)
	}
	_ = starter.Wait()

	if err := windows.SetEvent(asked); err != nil {
		t.Fatal(err)
	}
	if status, err := windows.WaitForSingleObject(answered, 10_000); err != nil || status != windows.WAIT_OBJECT_0 {
		t.Fatalf("desktop child did not outlive starter job: status=%d err=%v", status, err)
	}
}
