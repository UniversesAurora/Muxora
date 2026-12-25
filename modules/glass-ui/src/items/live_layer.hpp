// SPDX-License-Identifier: MIT
#pragma once

#include <QtQuick/private/qquickshadereffectsource_p.h>

namespace glass_ui {

// Items of the same window drawn into a texture, as ShaderEffectSource does.
// That asks for one more frame after each in which the items changed, though
// the texture was already drawn anew in the same frame. While a window is
// resized or its content moves, this halves the frame rate.
class LiveLayer : public QQuickShaderEffectSource {
    Q_OBJECT
    QML_ELEMENT
public:
    using QQuickShaderEffectSource::QQuickShaderEffectSource;

protected:
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;
};

} // namespace glass_ui
