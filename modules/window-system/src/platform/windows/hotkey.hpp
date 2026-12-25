// SPDX-License-Identifier: MIT
#pragma once

#include <QKeyCombination>

#include <qt_windows.h>

namespace window_system {

struct Hotkey {
    UINT modifiers = 0;
    UINT key = 0; // 0: no key of this keyboard gives it.
};

[[nodiscard]] Hotkey hotkeyOf(QKeyCombination combination);

} // namespace window_system
