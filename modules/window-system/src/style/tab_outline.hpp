// SPDX-License-Identifier: MIT
#pragma once

#include "tab_label_geometry.hpp"
#include "tab_visual_style.hpp"
#include <QPainterPath>

namespace window_system {

// The contours and slots every renderer and hit test of a strip share.
[[nodiscard]] QPainterPath tabOutline(const TabMetrics& metrics, const QRectF& tab, TabShape shape, bool selected, bool lifted = false);
[[nodiscard]] QRect folderChipRect(const TabMetrics& metrics, const QRect& header);
[[nodiscard]] QRect folderAddRect(const TabMetrics& metrics, const QRect& header);
// The outline of a folder's active tab, open toward the content so it meets
// the folder's line.
[[nodiscard]] QPainterPath folderOutlinePath(const TabMetrics& metrics, const QRect& tab, TabShape shape);
// Dark or light text, whichever reads on `background`.
[[nodiscard]] QColor textOn(const QColor& background);

} // namespace window_system
