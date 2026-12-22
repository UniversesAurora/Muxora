// SPDX-License-Identifier: MIT
#include "picture_item.hpp"

#include <QCoreApplication>
#include <QPointer>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRectangleNode>
#include <algorithm>

namespace window_system::quick {
namespace {

class PictureNode final : public QSGNode {
public:
    explicit PictureNode(QQuickWindow& window)
        : right(window.createRectangleNode()), below(window.createRectangleNode()), image(window.createImageNode())
    {
        appendChildNode(right); appendChildNode(below); appendChildNode(image);
        image->setOwnsTexture(true);
        image->setFiltering(QSGTexture::Nearest);
    }
    QSGRectangleNode* right;
    QSGRectangleNode* below;
    QSGImageNode* image;
};

} // namespace

void takePicture(QQuickItem& item, QSize size, QObject* context, std::function<void(QImage)> taken)
{
    const auto grab = item.grabToImage(size);
    if (!grab) return;
    // The render thread holds the grab while it draws, then posts ready() to
    // this thread. Let go here before that has been delivered, as when the
    // picture is no longer wanted, and the grab is destroyed over there while
    // this thread handles its event. So the window holds it, which outlives
    // its rendering, and it goes only after ready() has returned.
    QObject::connect(grab.data(), &QQuickItemGrabResult::ready, item.window(),
        [grab, context = QPointer<QObject>(context), taken = std::move(taken)] {
            QMetaObject::invokeMethod(qApp, [grab] {}, Qt::QueuedConnection);
            if (context) taken(grab->image());
        }, Qt::SingleShotConnection);
}

PictureItem::PictureItem(QQuickItem* parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void PictureItem::setPicture(QImage picture)
{
    picture_ = std::move(picture);
    fill_ = picture_.isNull() ? QColor() : picture_.pixelColor(picture_.width() - 1, picture_.height() - 1);
    pictureChanged_ = true;
    update();
}

void PictureItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) update();
}

QSGNode* PictureItem::updatePaintNode(QSGNode* previous, UpdatePaintNodeData*)
{
    if (!window() || picture_.isNull()) {
        delete previous;
        pictureChanged_ = true;
        return nullptr;
    }
    auto* node = previous ? static_cast<PictureNode*>(previous) : new PictureNode(*window());
    // Beside the picture only: it may be transparent.
    const auto size = picture_.deviceIndependentSize();
    const auto beside = [&](QSGRectangleNode* fill, const QRectF& rect) { fill->setRect(rect.isValid() ? rect : QRectF()); fill->setColor(fill_); };
    beside(node->right, QRectF(size.width(), 0, width() - size.width(), std::min(size.height(), height())));
    beside(node->below, QRectF(0, size.height(), width(), height() - size.height()));
    if (std::exchange(pictureChanged_, false)) {
        node->image->setTexture(window()->createTextureFromImage(picture_));
        node->image->setRect(QRectF(QPointF(), size));
    }
    return node;
}

} // namespace window_system::quick
