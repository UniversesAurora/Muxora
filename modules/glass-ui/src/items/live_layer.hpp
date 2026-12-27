// SPDX-License-Identifier: MIT
#pragma once

#include <QPointer>
#include <QtQuick/private/qquickshadereffectsource_p.h>

namespace glass_ui {

// Items of the same window drawn into a texture, as ShaderEffectSource does.
// That asks for one more frame after each in which the items changed, though
// the texture was already drawn anew in the same frame. While a window is
// resized or its content moves, this halves the frame rate.
class LiveLayer : public QQuickShaderEffectSource {
    Q_OBJECT
    QML_ELEMENT
    // Set before the layer is in a window itself, Qt counts it twice and lets
    // go of it once: it would keep the window after that is gone, and crash
    // then. So it only gets it there.
    Q_PROPERTY(QQuickItem* sourceItem READ wanted WRITE setWanted NOTIFY wantedChanged)
public:
    explicit LiveLayer(QQuickItem* parent = nullptr);
    [[nodiscard]] QQuickItem* wanted() const { return wanted_; }
    void setWanted(QQuickItem* source);

signals:
    void wantedChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;

private:
    void take();

    QPointer<QQuickItem> wanted_;
};

} // namespace glass_ui
