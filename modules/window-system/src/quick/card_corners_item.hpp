// SPDX-License-Identifier: MIT
#pragma once

#include "docking/tab_group_surface.hpp"
#include <QQuickItem>
#include <array>

namespace window_system::quick {

// Pages are square. This draws, above them, what lies outside the card's
// rounded corners: the dock's color with the card's edge and shadow. It alone
// shapes the corners, so the card below it is square too and no edge is
// antialiased twice.
class CardCornersItem final : public QQuickItem {
public:
    explicit CardCornersItem(QQuickItem* parent = nullptr);
    void setFrame(const TabGroupSurfaceFrame& frame, const QColor& background);

protected:
    QSGNode* updatePaintNode(QSGNode* previous, UpdatePaintNodeData*) override;

private:
    struct Corner {
        QImage image;
        QRectF target;
        quint64 imageRevision = 0;
        quint64 targetRevision = 0;
    };
    std::array<Corner, 4> corners_;
    ElevationRenderer renderer_;
    quint64 revision_ = 0;
};

} // namespace window_system::quick
