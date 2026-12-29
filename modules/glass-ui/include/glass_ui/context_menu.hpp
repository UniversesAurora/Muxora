// SPDX-License-Identifier: MIT
#pragma once

#include <QPointF>
#include <QRectF>
#include <QSizeF>

class QContextMenuEvent;
class QQuickItem;

namespace glass_ui {

struct ContextMenuTarget {
    QPointF globalPos;
    QRectF anchorRect; // Non-empty for keyboard or item anchors; empty for pointer.
    bool byKeyboard = false;
};

// Places a context menu near a pointer in global logical coordinates:
// tries bottom-right, bottom-left, top-right, top-left before minimal clamping.
[[nodiscard]] QPointF placeMenuAtPoint(const QPointF& pointer, const QSizeF& menuSize, const QRectF& bounds);

// Places a menu beside an anchor rectangle in global logical coordinates:
// prefers left-aligned below, flipping horizontally and vertically before clamping.
[[nodiscard]] QPointF placeMenuAtRect(const QRectF& anchor, const QSizeF& menuSize, const QRectF& bounds);

// Visible global rectangle of `item`, accounting for transforms and clipping ancestors.
[[nodiscard]] QRectF visibleItemRect(const QQuickItem* item);

// Visible global anchor rectangle for a keyboard-triggered context menu:
// text caret, current list/grid item, focused item, or `fallback`.
[[nodiscard]] QRectF keyboardAnchorRect(QQuickItem* focusItem, QQuickItem* fallback);

// Resolves a QContextMenuEvent into a pointer position or visible keyboard anchor.
[[nodiscard]] ContextMenuTarget resolveContextMenu(QQuickItem* target, const QContextMenuEvent* event,
                                                   QQuickItem* keyboardAnchor = nullptr);

} // namespace glass_ui
