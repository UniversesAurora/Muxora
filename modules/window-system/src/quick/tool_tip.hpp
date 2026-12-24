// SPDX-License-Identifier: MIT
#pragma once

#include <QRectF>
#include <QString>

class QQuickItem;

namespace window_system::quick {

// One hover tip at a time for items made in C++, the `ToolTip` of GlassUi in
// its own popup window. An area, in the anchor's coordinates, limits the tip
// to part of the anchor. Empty text lets it go.
void showToolTip(QQuickItem* anchor, const QString& text, QRectF area = {});
// The pointer left the anchor: the tip fades.
void leaveToolTip(QQuickItem* anchor);
// The anchor was pressed: the tip is gone at once.
void hideToolTip(QQuickItem* anchor);

} // namespace window_system::quick
