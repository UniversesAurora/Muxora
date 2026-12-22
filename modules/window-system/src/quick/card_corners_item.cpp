// SPDX-License-Identifier: MIT
#include "card_corners_item.hpp"

#include "shadow_node.hpp"
#include "style/rounded_path.hpp"
#include <algorithm>
#include <cmath>

namespace window_system::quick {
namespace {
class CornersNode final : public QSGNode {
public:
    CornersNode() { for (auto*& corner : corners) appendChildNode(corner = new ShadowNode(1)); }
    std::array<ShadowNode*, 4> corners;
};
} // namespace

CardCornersItem::CardCornersItem(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

void CardCornersItem::setFrame(const TabGroupSurfaceFrame& frame, const QColor& background)
{
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    const qreal room = std::min(frame.body.width(), frame.body.height()) / 2;
    const qreal reach = cornerReach(std::min(frame.radius, room), room);
    const auto& body = frame.body;
    const std::array<QPointF, 4> places{body.topLeft(), body.topRight() - QPointF(reach, 0),
        body.bottomLeft() - QPointF(0, reach), body.bottomRight() - QPointF(reach, reach)};
    // The images take whole pixels of the window. An edge within a pixel
    // would otherwise blend the image's border with the page below it.
    const QPointF origin = mapToScene({});
    const auto wholePixels = [&](QPointF place) {
        const auto first = [ratio](qreal value) { return std::floor(value * ratio + 1e-3); };
        const auto last = [ratio](qreal value) { return std::ceil(value * ratio - 1e-3); };
        const QPointF from = place + origin, to = from + QPointF(reach, reach);
        const QRectF pixels(QPointF(first(from.x()), first(from.y())), QPointF(last(to.x()), last(to.y())));
        return QRectF(pixels.topLeft() / ratio - origin, pixels.size() / ratio);
    };
    const auto plain = surfaceGeometry({body, frame.radius});
    for (size_t index = 0; index < corners_.size(); ++index) {
        auto& corner = corners_[index];
        const QRectF area = wholePixels(places[index]);
        QImage image;
        if (reach > 0) {
            // A tab at this corner continues the card's outline or shades it.
            const TabSurfaceAnchor* joined = nullptr;
            for (const auto& anchor : frame.anchors)
                if (!anchor.lifted && !anchor.foreground && !anchor.geometry.compact && anchor.presence.complete()
                    && surfaceShadowClip(anchor.geometry, elevationMargins(anchor.elevation).bottom()).intersects(area)) { joined = &anchor; break; }
            image = joined
                ? renderer_.outsideCorner(joined->geometry, area, frame.elevation, joined->elevation, frame.style, ratio, background)
                : renderer_.outsideCorner(plain, area, frame.elevation,
                                          elevationProfile(ElevationLevel::Flat), frame.style, ratio, background);
        }
        if (image.constBits() != corner.image.constBits()) { corner.image = image; corner.imageRevision = ++revision_; }
        if (corner.target != area) { corner.target = area; corner.targetRevision = ++revision_; }
    }
    update();
}

QSGNode* CardCornersItem::updatePaintNode(QSGNode* previous, UpdatePaintNodeData*)
{
    if (corners_[0].image.isNull()) { delete previous; return nullptr; }
    auto* node = previous ? static_cast<CornersNode*>(previous) : new CornersNode;
    for (size_t index = 0; index < corners_.size(); ++index) {
        const auto& corner = corners_[index];
        node->corners[index]->syncResource(*window(), corner.image, corner.imageRevision);
        const ElevationPatchQuad quad{corner.target, QRectF(QPointF(), QSizeF(corner.image.size()))};
        node->corners[index]->syncGeometry({&quad, 1}, corner.targetRevision);
    }
    return node;
}

} // namespace window_system::quick
