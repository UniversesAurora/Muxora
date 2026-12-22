// SPDX-License-Identifier: MIT
#pragma once
// Draws the shared shadow images in memory, to compare or measure them.
#include "style/elevation.hpp"
#include <QPainter>

namespace window_system {
inline void drawBody(QPainter& painter, ElevationRenderer& renderer, const QRectF& body, qreal radius,
                     const ElevationProfile& elevation, const ElevationStyle& style, const QRectF& excluded = {})
{
    const auto patch = renderer.bodyPatch(radius, elevation, style, painter.device()->devicePixelRatioF());
    painter.save();
    QPainterPath surrounding, local;
    surrounding.addRect(body.marginsAdded(elevationMargins(elevation))); local.addRect(excluded);
    if (!excluded.isEmpty()) painter.setClipPath(surrounding.subtracted(local), Qt::IntersectClip);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto& quad : patch.quads(body, radius)) painter.drawImage(quad.target, patch.image, quad.sourcePixels);
    painter.restore();
}

inline void drawAnchor(QPainter& painter, ElevationRenderer& renderer, const SurfaceGeometry& geometry,
                       const ElevationProfile& body, const ElevationProfile& anchor, const ElevationStyle& style, bool incremental = false)
{
    const auto patch = renderer.anchorPatch(geometry, body, anchor, style, painter.device()->devicePixelRatioF(), incremental);
    for (const auto& quad : patch.quads()) painter.drawImage(quad.target, patch.image, quad.sourcePixels);
}
} // namespace window_system
