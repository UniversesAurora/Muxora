// SPDX-License-Identifier: MIT
#include "backdrop_item.hpp"

#include <QQuickWindow>

namespace glass_ui {

BackdropItem::BackdropItem(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void BackdropItem::setSource(QQuickItem* source)
{
    if (source == source_)
        return;
    source_ = source;
    emit sourceChanged();
    update();
}

void BackdropItem::addUser()
{
    if (++users_ == 1)
        emit usedChanged();
}

void BackdropItem::removeUser()
{
    Q_ASSERT(users_ > 0);
    // Later: as a window goes with its glass, it is still going through the
    // layer that is given up on this.
    if (--users_ == 0)
        QMetaObject::invokeMethod(this, &BackdropItem::usedChanged, Qt::QueuedConnection);
}

std::shared_ptr<BackdropTexture> BackdropItem::texture()
{
    if (!source_ || !source_->isTextureProvider() || !window()->rhi())
        return nullptr;
    auto texture = texture_.lock();
    if (!texture) {
        texture = std::make_shared<BackdropTexture>(window());
        texture_ = texture;
    }
    texture->setSource(source_->textureProvider(), size());
    return texture;
}

void BackdropItem::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange) {
        // The render thread of the last window may not have let go yet.
        texture_.reset();
        anchor_ = std::make_shared<Anchor>();
    }
}

QSGNode* BackdropItem::updatePaintNode(QSGNode* node, UpdatePaintNodeData*)
{
    // Draws nothing, only marks the place.
    return node ? node : new AnchorNode(anchor_);
}

} // namespace glass_ui
