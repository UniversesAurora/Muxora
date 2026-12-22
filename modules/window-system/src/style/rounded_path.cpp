// SPDX-License-Identifier: MIT
#include "rounded_path.hpp"

#include <QLineF>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace window_system {

qreal cornerReach(qreal radius, qreal room) { return std::min(cornerReach(radius), std::max(radius, room)); }

void cornerTo(QPainterPath& path, QPointF corner, QPointF end, qreal radius, qreal reach)
{
    if (radius <= 0 || reach <= 0) { path.lineTo(corner); return; }
    const QPointF from = (path.currentPosition() - corner) / reach;
    const QPointF to = (end - corner) / QLineF(corner, end).length();
    // A circular arc in the middle; on each side a cubic that leaves the
    // edge with no curvature and meets the arc with the arc's.
    const qreal smoothing = std::clamp(reach / radius - 1, qreal(0), cornerSmoothing);
    const qreal arc = qDegreesToRadians(90 * (1 - smoothing));
    const qreal turn = qDegreesToRadians(45 * smoothing);
    const qreal chord = std::sin(arc / 2) * radius * std::sqrt(2.0);
    const qreal c = radius * std::tan(turn / 2) * std::cos(turn);
    const qreal d = c * std::tan(turn);
    const qreal x = d + chord;
    const qreal b = smoothing > 0 ? 1.5 * radius * std::pow(std::tan(turn / 2), 2) / std::sin(turn) : 0;
    const qreal a = reach - x - c - b;
    const qreal handle = 4.0 / 3 * std::tan(arc / 4) * radius;
    const auto at = [&](qreal along, qreal across) { return corner + from * along + to * across; };
    const qreal hx = x - handle * std::cos(turn), hy = d + handle * std::sin(turn);
    if (smoothing > 0) path.cubicTo(at(reach - a, 0), at(reach - a - b, 0), at(x, d));
    path.cubicTo(at(hx, hy), at(hy, hx), at(d, x));
    if (smoothing > 0) path.cubicTo(at(0, reach - a - b), at(0, reach - a), at(0, reach));
}

QPainterPath roundedRectangle(const QRectF& rect, qreal radius)
{
    QPainterPath path;
    const qreal room = std::min(rect.width(), rect.height()) / 2;
    radius = std::min(radius, room);
    if (radius <= 0) { path.addRect(rect); return path; }
    const qreal reach = cornerReach(radius, room);
    const QPointF x(reach, 0), y(0, reach);
    path.moveTo(rect.topLeft() + x);
    path.lineTo(rect.topRight() - x);
    cornerTo(path, rect.topRight(), rect.topRight() + y, radius, reach);
    path.lineTo(rect.bottomRight() - y);
    cornerTo(path, rect.bottomRight(), rect.bottomRight() - x, radius, reach);
    path.lineTo(rect.bottomLeft() + x);
    cornerTo(path, rect.bottomLeft(), rect.bottomLeft() - y, radius, reach);
    path.lineTo(rect.topLeft() + y);
    cornerTo(path, rect.topLeft(), rect.topLeft() + x, radius, reach);
    path.closeSubpath();
    return path;
}

} // namespace window_system
