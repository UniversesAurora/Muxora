#include "background_node.hpp"

namespace terminal_view::detail {
namespace {

// Where something of this size begins on one axis.
qreal startOf(qreal size, qreal space, bool atStart, bool atEnd)
{
    // On a whole pixel, so that a picture in its own size stays sharp.
    return atStart ? 0 : qRound(atEnd ? space - size : (space - size) / 2);
}

// The whole picture, in pixels; outside of the terminal where it is larger.
QRectF place(const BackgroundPicture& picture, QSizeF space)
{
    using enum BackgroundPicture::Fit;
    QSizeF size = picture.image->size();
    if (picture.fit == Fill)
        size.scale(space, Qt::KeepAspectRatioByExpanding);
    else if (picture.fit == Whole)
        size.scale(space, Qt::KeepAspectRatio);
    else if (picture.fit == Stretch)
        size = space;
    const Qt::Alignment at = picture.position;
    return {QPointF(startOf(size.width(), space.width(), at & Qt::AlignLeft, at & Qt::AlignRight),
                    startOf(size.height(), space.height(), at & Qt::AlignTop, at & Qt::AlignBottom)),
            size};
}

} // namespace

BackgroundNode::BackgroundNode()
    : geometry_(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4)
{
    setFlag(OwnedByParent, false); // As the other members of TerminalNode.
    node_.setFlag(OwnedByParent, false);
    node_.setGeometry(&geometry_);
    node_.setMaterial(&material_);
    material_.setFiltering(QSGTexture::Linear);
    material_.setMipmapFiltering(QSGTexture::Linear); // Photos are often shown much smaller.
}

void BackgroundNode::update(QQuickWindow* window, const BackgroundPicture& picture, const QRectF& area, qreal devicePixelRatio)
{
    if (picture == picture_ && area == area_ && devicePixelRatio == devicePixelRatio_)
        return;
    const bool other = picture.image != picture_.image;
    picture_ = picture;
    area_ = area;
    devicePixelRatio_ = devicePixelRatio;
    if (other) {
        if (node_.parent())
            removeChildNode(&node_);
        material_.setTexture(nullptr);
        texture_.reset();
        if (!picture.image)
            return;
        texture_.reset(window->createTextureFromImage(*picture.image, QQuickWindow::TextureHasMipmaps));
        material_.setTexture(texture_.get());
        appendChildNode(&node_);
    } else if (!picture.image) {
        return;
    }
    setOpacity(picture.opacity);
    // Otherwise one edge would shine through at the other.
    const auto wrap = picture.fit == BackgroundPicture::Fit::Tile ? QSGTexture::Repeat : QSGTexture::ClampToEdge;
    material_.setHorizontalWrapMode(wrap);
    material_.setVerticalWrapMode(wrap);
    node_.markDirty(DirtyMaterial);
    const QRectF space(QPointF(), area.size() * devicePixelRatio);
    const QRectF whole = place(picture, space.size());
    const QRectF shown = picture.fit == BackgroundPicture::Fit::Tile ? space : whole & space;
    const QRectF part((shown.x() - whole.x()) / whole.width(), (shown.y() - whole.y()) / whole.height(),
                      shown.width() / whole.width(), shown.height() / whole.height());
    QSGGeometry::updateTexturedRectGeometry(&geometry_, QRectF(area.topLeft() + shown.topLeft() / devicePixelRatio, shown.size() / devicePixelRatio), part);
    node_.markDirty(DirtyGeometry);
}

} // namespace terminal_view::detail
