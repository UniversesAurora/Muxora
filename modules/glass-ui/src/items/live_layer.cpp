// SPDX-License-Identifier: MIT
#include "live_layer.hpp"

namespace glass_ui {

QSGNode* LiveLayer::updatePaintNode(QSGNode* node, UpdatePaintNodeData* data)
{
    node = QQuickShaderEffectSource::updatePaintNode(node, data);
    // What uses the texture is still told, through the texture provider.
    if (sourceItem())
        disconnect(textureProvider()->texture(), SIGNAL(updateRequested()), this, SLOT(update()));
    return node;
}

} // namespace glass_ui
