#include "common/session_lock.hpp"

#include <windows.h>
#include <wtsapi32.h>

namespace muxora {

bool callWhenLocked(std::function<void()> function)
{
    static std::function<void()> call;
    call = std::move(function);
    WNDCLASSW type{};
    type.lpszClassName = L"MuxoraSessionLock";
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = [](HWND window, UINT message, WPARAM what, LPARAM more) -> LRESULT {
        if (message == WM_WTSSESSION_CHANGE && what == WTS_SESSION_LOCK)
            call();
        return DefWindowProcW(window, message, what, more);
    };
    RegisterClassW(&type);
    const HWND window = CreateWindowW(type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    return window && WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);
}

} // namespace muxora
