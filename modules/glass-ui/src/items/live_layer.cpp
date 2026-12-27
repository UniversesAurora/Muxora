// SPDX-License-Identifier: MIT
#include "live_layer.hpp"

namespace glass_ui {

LiveLayer::LiveLayer(QQuickItem* parent)
    : QQuickShaderEffectSource(parent)
{
    // One that is set before it is in a window itself is held twice and let go
    // once: it keeps the window after that is gone, and crashes then.
    connect(this, &QQuickShaderEffectSource::sourceItemChanged, this,
        [this] { Q_ASSERT(!sourceItem() || window() || !sourceItem()->window()); });
}

QSGNode* LiveLayer::updatePaintNode(QSGNode* node, UpdatePaintNodeData* data)
{
    node = QQuickShaderEffectSource::updatePaintNode(node, data);
    // What uses the texture is still told, through the texture provider.
    if (sourceItem())
        disconnect(textureProvider()->texture(), SIGNAL(updateRequested()), this, SLOT(update()));
    return node;
}

} // namespace glass_ui
