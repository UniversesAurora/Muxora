// SPDX-License-Identifier: MIT
#include "../window_cloak.hpp"

#include <QWindow>
#include <windows.h>
#include <dwmapi.h>

namespace glass_ui {

void setCloaked(QWindow* window, bool cloaked)
{
    if (!window->handle())
        return;
    const BOOL value = cloaked;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), DWMWA_CLOAK, &value, sizeof(value));
}

} // namespace glass_ui
