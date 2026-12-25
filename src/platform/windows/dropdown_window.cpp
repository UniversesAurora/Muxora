#include "dropdown_window.hpp"

#include <QWindow>

#include <qt_windows.h>

namespace muxora {
namespace {

HWND handleOf(const QWindow& window)
{
    return reinterpret_cast<HWND>(window.winId());
}

} // namespace

void setAlwaysOnTop(QWindow& window, bool onTop)
{
    // The flag of Qt would also write the style, which the window frame has changed.
    SetWindowPos(handleOf(window), onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void showUpperPart(QWindow& window, double share)
{
    RECT outer{};
    GetWindowRect(handleOf(window), &outer);
    // The window keeps the region. Without one it has its shadow and round corners again.
    SetWindowRgn(handleOf(window), share < 1 ? CreateRectRgn(0, 0, outer.right - outer.left, qRound((outer.bottom - outer.top) * share)) : nullptr, TRUE);
}

void hideAndReturnFocus(QWindow& window)
{
    // Qt hides without activating another window, and then none has the keyboard.
    ShowWindow(handleOf(window), SW_HIDE);
    window.hide();
}

bool hasFocus(const QWindow& window)
{
    const HWND handle = handleOf(window);
    if (!IsWindowEnabled(handle))
        return true;
    HWND active = GetActiveWindow(); // None while another program is in front.
    while (active && active != handle)
        active = GetWindow(active, GW_OWNER);
    return active;
}

} // namespace muxora
