// SPDX-License-Identifier: MIT
// Runs a test program on a Windows desktop of its own:
//   window-system-test-desktop [--input] [--scale <factor>] <program> [arguments]
// Its windows never show on the user's desktop, and no other program can take
// their activation, so several such programs can run at once. The real pointer
// exists only on the user's desktop: with --input the program runs there, and
// the pointer returns to its place afterwards. With --scale the program's
// windows have that scale whatever the user's display is set to.
#include <windows.h>
#include <shellscalingapi.h>
#include <cstdio>
#include <cwchar>
#include <iterator>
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

// Qt multiplies its own factor with the display's scale.
bool setScale(const wchar_t* wanted)
{
    UINT dpi = 0, vertical = 0;
    const HMONITOR primary = MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
    if (FAILED(GetDpiForMonitor(primary, MDT_EFFECTIVE_DPI, &dpi, &vertical))) return false;
    wchar_t factor[32];
    std::swprintf(factor, std::size(factor), L"%.17g", std::wcstod(wanted, nullptr) * USER_DEFAULT_SCREEN_DPI / dpi);
    return SetEnvironmentVariableW(L"QT_SCALE_FACTOR", factor);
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

} // namespace

int wmain(int count, wchar_t** arguments)
{
    int next = 1;
    wchar_t* command = afterFirstArgument(GetCommandLineW());
    const auto take = [&] { command = afterFirstArgument(command); return arguments[next++]; };
    const bool input = next < count && std::wstring_view(arguments[next]) == L"--input" && take();
    const wchar_t* scale = nullptr;
    if (next + 1 < count && std::wstring_view(arguments[next]) == L"--scale") { take(); scale = take(); }
    if (!*command) {
        std::fputs("usage: window-system-test-desktop [--input] [--scale <factor>] <program> [arguments]\n", stderr);
        return 125;
    }

    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    // A display that is off signals no refresh, and Qt would wait for one
    // before every frame. With its timer instead, windows keep drawing at the
    // display's rate whether it is on or off.
    SetEnvironmentVariableW(L"QT_D3D_NO_VBLANK_THREAD", L"1");
    std::wstring name = L"window-system-test-" + std::to_wstring(GetCurrentProcessId());
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (scale && !setScale(scale)) return fail("setting the scale");
    POINT pointer{};
    if (input) {
        // Refused while the session is locked: the test could not move it.
        if (!GetCursorPos(&pointer)) return fail("reading the pointer");
    } else {
        const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop) return fail("CreateDesktop");
        if (!SetThreadDesktop(desktop) || !showBackdrop()) return fail("showing the backdrop");
    }

    // The program and its children end with this process, also when CTest
    // stops it after a timeout.
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return fail("CreateJobObject");

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    if (!input) startup.lpDesktop = name.data();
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

    ResumeThread(process.hThread);
    waitFor(process.hProcess);
    if (input) SetCursorPos(pointer.x, pointer.y);

    DWORD result = 125;
    GetExitCodeProcess(process.hProcess, &result);
    return int(result);
}
