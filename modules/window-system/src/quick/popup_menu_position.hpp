// SPDX-License-Identifier: MIT
#pragma once

#include <QRect>

namespace window_system {
// Anchor geometry is global and uses the trigger's screen, including monitors
// left of the primary screen. Prefer matching left edges below the trigger;
// fall back to matching right edges above it before clamping to the work area.
[[nodiscard]] QPoint popupMenuPosition(const QRect& anchor, QSize menuSize, const QRect& available);
} // namespace window_system
