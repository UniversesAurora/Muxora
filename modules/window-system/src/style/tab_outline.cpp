// SPDX-License-Identifier: MIT
#include "tab_outline.hpp"
#include "rounded_path.hpp"
#include <algorithm>
#include <cmath>

namespace window_system {
namespace {

// A rectangle with its two outer corners rounded. Selected tabs also flare
// into the content with small concave corners, so tab and content read as
// one surface.
QPainterPath openTabPath(qreal left, qreal right, qreal outer, qreal inner, qreal radius, qreal flare)
{
    QPainterPath path;
    const qreal toward = inner > outer ? 1 : -1, half = std::min(right - left, std::abs(inner - outer)) / 2;
    radius = std::min(radius, half);
    const qreal reach = cornerReach(radius, half) * toward, flareReach = cornerReach(flare, half) * toward;
    path.moveTo(left - std::abs(flareReach), inner);
    cornerTo(path, {left, inner}, {left, inner - flareReach}, flare, std::abs(flareReach));
    path.lineTo(left, outer + reach);
    cornerTo(path, {left, outer}, {left + std::abs(reach), outer}, radius, std::abs(reach));
    path.lineTo(right - std::abs(reach), outer);
    cornerTo(path, {right, outer}, {right, outer + reach}, radius, std::abs(reach));
    path.lineTo(right, inner - flareReach);
    cornerTo(path, {right, inner}, {right + std::abs(flareReach), inner}, flare, std::abs(flareReach));
    return path;
}

QPainterPath tabPath(const QRectF& rect, qreal radius, bool top, qreal flare)
{
    auto path = openTabPath(rect.left(), rect.right(), top ? rect.top() : rect.bottom(), top ? rect.bottom() : rect.top(), radius, flare);
    path.closeSubpath();
    return path;
}

} // namespace

QPainterPath tabOutline(const TabMetrics& metrics, const QRectF& tab, TabShape shape, bool selected, bool lifted)
{
    if (shape == TabShape::Top || shape == TabShape::Bottom)
        return tabPath(tab, metrics.radius, shape == TabShape::Top, selected && !lifted ? metrics.controlRadius : 0);
    return roundedRectangle(tab, metrics.radius);
}

QColor textOn(const QColor& background)
{
    // Relative luminance (sRGB weights) decides dark or light text.
    const qreal luminance = 0.2126 * background.redF() + 0.7152 * background.greenF() + 0.0722 * background.blueF();
    return luminance > 0.6 ? QColor(0x1f, 0x1f, 0x1f) : QColor(Qt::white);
}

QRect folderChipRect(const TabMetrics& metrics, const QRect& header)
{
    return header.adjusted(metrics.folderChipMargin, metrics.folderChipInset, -metrics.folderChipMargin, -metrics.folderChipInset);
}

QRect folderAddRect(const TabMetrics& metrics, const QRect& header)
{
    // Left of the chevron at the row's end.
    const int size = metrics.folderButton;
    return QRect(header.right() - 2 * size - 2, header.center().y() - size / 2, size, size);
}

QPainterPath folderOutlinePath(const TabMetrics& metrics, const QRect& tab, TabShape shape)
{
    const qreal half = metrics.folderOutline / 2;
    const QRectF rect = QRectF(tab).adjusted(half, shape == TabShape::Top ? half : 0, -half, shape == TabShape::Bottom ? -half : 0);
    if (shape == TabShape::Row || shape == TabShape::Tile) return roundedRectangle(rect, metrics.radius);
    // The tab's outline without its open edge, flaring into the folder line.
    const bool top = shape == TabShape::Top;
    const qreal inner = top ? rect.bottom() + half - metrics.folderLine / 2.0 : rect.top() - half + metrics.folderLine / 2.0;
    return openTabPath(rect.left(), rect.right(), top ? rect.top() : rect.bottom(), inner, metrics.radius, metrics.controlRadius);
}

} // namespace window_system
