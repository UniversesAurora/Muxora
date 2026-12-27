// SPDX-License-Identifier: MIT
#include "live_layer.hpp"

namespace glass_ui {

LiveLayer::LiveLayer(QQuickItem* parent)
    : QQuickShaderEffectSource(parent)
{
    connect(this, &QQuickItem::windowChanged, this, &LiveLayer::take);
}

void LiveLayer::setWanted(QQuickItem* source)
{
    if (source == wanted_)
        return;
    wanted_ = source;
    take();
    emit wantedChanged();
}

void LiveLayer::take() { setSourceItem(window() ? wanted_ : nullptr); }

QSGNode* LiveLayer::updatePaintNode(QSGNode* node, UpdatePaintNodeData* data)
{
    node = QQuickShaderEffectSource::updatePaintNode(node, data);
    // What uses the texture is still told, through the texture provider.
    if (sourceItem())
        disconnect(textureProvider()->texture(), SIGNAL(updateRequested()), this, SLOT(update()));
    return node;
}

} // namespace glass_ui
