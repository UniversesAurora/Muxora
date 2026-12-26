// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>

namespace window_system {
// The accent color that the user chose in the system, as it is there. An
// ApplicationPaletteChange of the application comes when it changes.
[[nodiscard]] QColor systemAccentColor();
} // namespace window_system
