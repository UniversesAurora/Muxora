// SPDX-License-Identifier: MIT
#include "tab_group_surface.hpp"

#include <QtMath>

namespace window_system {

void prepareTabGroupSurfaceFrame(TabGroupSurfaceFrame& frame)
{
    frame.bounds = {};
    frame.paintRegion = {};
    if (frame.body.isEmpty()) return;
    QRectF bounds = frame.body.marginsAdded(elevationMargins(elevationProfile(ElevationLevel::BodyRaised)));
    for (const auto& anchor : frame.anchors)
        bounds |= anchor.presence.mapRect(anchor.geometry.anchorPath.boundingRect().marginsAdded(elevationMargins(anchor.elevation)));
    if (frame.column)
        bounds |= frame.column->body.marginsAdded(elevationMargins(elevationProfile(ElevationLevel::ColumnOverlay)));
    frame.bounds = bounds.toAlignedRect();
    const int inset = qCeil(frame.radius) + 1;
    frame.paintRegion = QRegion(frame.bounds) - frame.body.toRect().adjusted(inset, inset, -inset, -inset);
}

} // namespace window_system
