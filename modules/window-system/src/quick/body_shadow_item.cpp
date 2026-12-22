// SPDX-License-Identifier: MIT
#include "body_shadow_item.hpp"

#include "shadow_node.hpp"
#include <algorithm>

namespace window_system::quick {
BodyShadowItem::BodyShadowItem(QQuickItem* parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void BodyShadowItem::setShadow(qreal radius, const ElevationProfile& profile, const ElevationStyle& style)
{
    if (radius_ == radius && profile_ == profile && style_ == style) return;
    radius_ = radius; profile_ = profile; style_ = style;
    resourceDirty_ = true;
    prepareResource();
}

void BodyShadowItem::prepareResource()
{
    if (width() <= 0 || height() <= 0) { update(); return; }
    const qreal radius = std::max(qreal(0), std::min({radius_, width() / 2, height() / 2}));
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    if (resourceDirty_ || preparedRadius_ != radius || patch_.devicePixelRatio != ratio) {
        auto next = profile_.edgeOpacity <= 0 && profile_.key.opacity <= 0 && profile_.ambient.opacity <= 0
            ? ElevationBodyPatch{} : renderer_.bodyPatch(radius, profile_, style_, ratio);
        if (next.image.constBits() != patch_.image.constBits()) ++resourceRevision_;
        patch_ = std::move(next);
        preparedRadius_ = radius;
        resourceDirty_ = false;
    }
    ++geometryRevision_; update();
}

void BodyShadowItem::geometryChange(const QRectF& current, const QRectF& previous)
{
    QQuickItem::geometryChange(current, previous);
    if (current.size() != previous.size()) prepareResource();
}

void BodyShadowItem::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange || change == ItemDevicePixelRatioHasChanged) prepareResource();
}

ShadowRenderStats BodyShadowItem::renderStats() const
{
    return {textureUploads_.load(std::memory_order_relaxed), imageBytesUploaded_.load(std::memory_order_relaxed),
            geometryUpdates_.load(std::memory_order_relaxed)};
}

QSGNode* BodyShadowItem::updatePaintNode(QSGNode* previous, UpdatePaintNodeData*)
{
    if (patch_.image.isNull() || width() <= 0 || height() <= 0) { delete previous; return nullptr; }
    auto* node = previous ? static_cast<ShadowNode*>(previous) : new ShadowNode(8);
    if (node->syncResource(*window(), patch_.image, resourceRevision_)) {
        textureUploads_.fetch_add(1, std::memory_order_relaxed);
        imageBytesUploaded_.fetch_add(quint64(patch_.image.sizeInBytes()), std::memory_order_relaxed);
    }
    const auto quads = patch_.quads(QRectF(QPointF(), size()), preparedRadius_);
    if (node->syncGeometry(quads, geometryRevision_))
        geometryUpdates_.fetch_add(1, std::memory_order_relaxed);
    return node;
}

} // namespace window_system::quick
