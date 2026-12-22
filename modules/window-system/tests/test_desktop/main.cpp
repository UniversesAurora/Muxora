// SPDX-License-Identifier: MIT
// Runs a test program on a Windows desktop of its own:
//   window-system-test-desktop [--input] <program> [arguments]
// Its windows never show on the user's desktop, and no other program can take
// their activation, so several such programs can run at once. Windows
// delivers the real pointer and keyboard only to the desktop on the screen:
// --input puts the test's desktop there until the program ends.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace {
int fail(const char* what)
{
    std::fprintf(stderr, "test desktop: %s failed, error %lu\n", what, GetLastError());
    return 125;
}

// The rest of a command line after its first argument, quoting untouched.
wchar_t* afterFirstArgument(wchar_t* line)
{
    bool quoted = false;
    for (; *line && (quoted || (*line != L' ' && *line != L'\t')); ++line)
        if (*line == L'"') quoted = !quoted;
    while (*line == L' ' || *line == L'\t') ++line;
    return line;
}

// A window behind all others, as the shell has on the user's desktop. When
// the program's last window closes it takes the activation; without it Qt
// can miss that change and never activate a next window made at the same
// address. The program may always take the activation back.
LRESULT CALLBACK backdropProc(HWND window, UINT message, WPARAM first, LPARAM second)
{
    if (message == WM_ACTIVATE && LOWORD(first) != WA_INACTIVE) AllowSetForegroundWindow(ASFW_ANY);
    // Taking the activation must not raise it over the program's windows.
    if (message == WM_WINDOWPOSCHANGING) {
        auto* position = reinterpret_cast<WINDOWPOS*>(second);
        position->hwndInsertAfter = HWND_BOTTOM;
        position->flags &= ~UINT(SWP_NOZORDER);
    }
    return DefWindowProcW(window, message, first, second);
}

bool showBackdrop()
{
    WNDCLASSW type{};
    type.lpfnWndProc = backdropProc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_APPWORKSPACE + 1);
    type.lpszClassName = L"window-system-test-backdrop";
    return RegisterClassW(&type) && CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN),
        nullptr, nullptr, type.hInstance, nullptr);
}

// Serves the backdrop until the program ends.
void waitFor(HANDLE process)
{
    while (MsgWaitForMultipleObjects(1, &process, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
}

std::wstring desktopOnScreen()
{
    wchar_t name[128]{};
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop || !GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr)) return {};
    return name;
}

bool switchToUserDesktop()
{
    const HDESK desktop = OpenDesktopW(L"Default", 0, FALSE, DESKTOP_SWITCHDESKTOP);
    return desktop && SwitchDesktop(desktop);
}

// A second copy of this program, so that the screen returns to the user even
// when this one is stopped halfway: Windows would leave it on the test's
// empty desktop. It waits for the inherited handle of this process.
bool startGuard(const std::wstring& desktop)
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    HANDLE self = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &self, SYNCHRONIZE, TRUE, 0)) return false;
    std::wstring command = L"\"" + std::wstring(path) + L"\" --guard " + std::to_wstring(reinterpret_cast<std::uintptr_t>(self)) + L" " + desktop;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(path, command.data(), nullptr, nullptr, TRUE, DETACHED_PROCESS, nullptr, nullptr, &startup, &process);
    CloseHandle(self);
    return started;
}
} // namespace

int wmain(int count, wchar_t** arguments)
{
    if (count == 4 && std::wstring_view(arguments[1]) == L"--guard") {
        WaitForSingleObject(reinterpret_cast<HANDLE>(std::stoull(arguments[2])), INFINITE);
        // The next test may have the screen already.
        return desktopOnScreen() != arguments[3] || switchToUserDesktop() ? 0 : 125;
    }
    const bool input = count > 1 && std::wstring_view(arguments[1]) == L"--input";
    wchar_t* command = afterFirstArgument(GetCommandLineW());
    if (input) command = afterFirstArgument(command);
    if (!*command) { std::fputs("usage: window-system-test-desktop [--input] <program> [arguments]\n", stderr); return 125; }

    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    // A display that is off signals no refresh, and Qt would wait for one
    // before every frame. With its timer instead, windows keep drawing at the
    // display's rate whether it is on or off.
    SetEnvironmentVariableW(L"QT_D3D_NO_VBLANK_THREAD", L"1");
    std::wstring name = L"window-system-test-" + std::to_wstring(GetCurrentProcessId());
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return fail("CreateDesktop");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (!SetThreadDesktop(desktop) || !showBackdrop()) return fail("showing the backdrop");

    // The program and its children end with this process, also when CTest
    // stops it after a timeout.
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return fail("CreateJobObject");

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.lpDesktop = name.data();
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command, nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &process))
        return fail("CreateProcess");
    if (!AssignProcessToJobObject(job, process.hProcess)) {
        const int result = fail("AssignProcessToJobObject");
        TerminateProcess(process.hProcess, 125);
        return result;
    }

    // Refused while the session is locked: the program must not run then, its
    // input would go nowhere.
    if (input && (!startGuard(name) || !SwitchDesktop(desktop))) return fail("SwitchDesktop");
    ResumeThread(process.hThread);
    waitFor(process.hProcess);
    if (input && !switchToUserDesktop()) return fail("SwitchDesktop back");

    DWORD result = 125;
    GetExitCodeProcess(process.hProcess, &result);
    return int(result);
}
