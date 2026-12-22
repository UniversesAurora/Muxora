// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QImage>
#include <QQuickItem>

#include <functional>

namespace window_system::quick {

// Takes a picture of `item` as it is next drawn, at `size` or its own, and
// hands it to `taken` unless `context` is gone by then.
void takePicture(QQuickItem& item, QSize size, QObject* context, std::function<void(QImage)> taken);

// A still picture of content (tab strip design 6.4): at its own size from the top left, the rest of the
// item filled with the picture's bottom-right color. A picture may be
// transparent; a null one draws nothing.
class PictureItem final : public QQuickItem {
    Q_OBJECT
public:
    explicit PictureItem(QQuickItem* parent = nullptr);
    void setPicture(QImage picture);
    [[nodiscard]] const QImage& picture() const { return picture_; }

protected:
    QSGNode* updatePaintNode(QSGNode* previous, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& now, const QRectF& previous) override;

private:
    QImage picture_;
    QColor fill_;
    bool pictureChanged_ = false;
};

} // namespace window_system::quick
