// SPDX-License-Identifier: MIT
#pragma once

#include <QPainterPath>
#include <QRectF>

namespace window_system {

// Rounded corners whose curvature grows from the straight edge instead of
// starting at once, as a circular arc's does. The same radius then looks
// round without a visible joint; the curve reaches farther along each edge.
inline constexpr qreal cornerSmoothing = 0.6;

// How far a corner of this radius reaches along its edges, given the room.
[[nodiscard]] qreal cornerReach(qreal radius, qreal room);
[[nodiscard]] inline qreal cornerReach(qreal radius) { return radius * (1 + cornerSmoothing); }

// Continues from a straight edge around `corner` to the point `reach` away
// from it towards `end`. The path must stand `reach` before the corner on an
// axis-parallel edge. With no room beyond the radius the curve is a circle's.
void cornerTo(QPainterPath& path, QPointF corner, QPointF end, qreal radius, qreal reach);

[[nodiscard]] QPainterPath roundedRectangle(const QRectF& rect, qreal radius);

} // namespace window_system
