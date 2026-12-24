// SPDX-License-Identifier: MIT
#include "popup_menu_position.hpp"

#include <algorithm>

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

} // namespace window_system
