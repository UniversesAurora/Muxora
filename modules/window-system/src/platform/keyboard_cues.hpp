// SPDX-License-Identifier: MIT
#pragma once

#include <QtCore/qnamespace.h>

namespace window_system {

// Whether the system asks for access key underlines at all times. Windows
// otherwise shows them only while the keyboard drives menus (Alt held, or a
// menu opened from the keyboard); elsewhere they always show.
[[nodiscard]] bool keyboardCuesAlwaysShown();

// Held, it turns some items of a menu into others. In Windows, Shift is what
// makes Delete final.
#ifdef Q_OS_MACOS
inline constexpr auto alternateKey = Qt::Key_Alt;
inline constexpr auto alternateModifier = Qt::AltModifier;
#else
inline constexpr auto alternateKey = Qt::Key_Shift;
inline constexpr auto alternateModifier = Qt::ShiftModifier;
#endif

} // namespace window_system
