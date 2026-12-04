// SPDX-License-Identifier: MIT
#include "popup_frame.hpp"
#include <QWindow>
#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace window_system {

QPoint popupMenuPosition(const QRect& anchor, QSize size, const QRect& available)
{
    if (!anchor.isValid() || !available.isValid()) return anchor.bottomLeft() + QPoint(0, 1);
    int x = anchor.left();
    int y = anchor.bottom() + 1;
    if (x + size.width() > available.right() + 1) x = anchor.right() + 1 - size.width();
    if (y + size.height() > available.bottom() + 1) y = anchor.top() - size.height();
    x = std::clamp(x, available.left(), std::max(available.left(), available.right() + 1 - size.width()));
    y = std::clamp(y, available.top(), std::max(available.top(), available.bottom() + 1 - size.height()));
    return {x, y};
}

void preparePopupFrame(QWindow* popup)
{
    if (!popup || !popup->handle()) return;
#ifdef Q_OS_WIN
    const auto handle = reinterpret_cast<HWND>(popup->winId());
    const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    const auto squareStyle = style & ~(WS_BORDER | WS_DLGFRAME | WS_THICKFRAME);
    const auto extended = GetWindowLongPtrW(handle, GWL_EXSTYLE);
    const auto squareExtended = extended & ~(WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE);
    if (style != squareStyle || extended != squareExtended) {
        SetWindowLongPtrW(handle, GWL_STYLE, squareStyle);
        SetWindowLongPtrW(handle, GWL_EXSTYLE, squareExtended);
        SetWindowPos(handle, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    constexpr DWORD cornerPreferenceAttribute = 33;
    const DWORD squareCorners = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(handle, cornerPreferenceAttribute, &squareCorners, sizeof(squareCorners));
    constexpr DWORD borderColorAttribute = 34;
    const COLORREF noBorder = 0xfffffffe; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(handle, borderColorAttribute, &noBorder, sizeof(noBorder));
#endif
}

} // namespace window_system
