#pragma once

#include <terminal_view/background_picture.hpp>

#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGOpacityNode>
#include <QSGTextureMaterial>
#include <memory>

namespace terminal_view::detail {

class BackgroundNode final : public QSGOpacityNode {
public:
    BackgroundNode();

    // The size is that of the item.
    void update(QQuickWindow* window, const BackgroundPicture& picture, QSizeF size, qreal devicePixelRatio);

private:
    BackgroundPicture picture_;
    QSizeF size_;
    qreal devicePixelRatio_ = 0;
    std::unique_ptr<QSGTexture> texture_;
    QSGTextureMaterial material_;
    QSGGeometry geometry_;
    QSGGeometryNode node_;
};

} // namespace terminal_view::detail
