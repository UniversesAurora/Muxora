// SPDX-License-Identifier: MIT
#include "edge_bar_item.hpp"

namespace window_system::quick {

EdgeBarItem::EdgeBarItem(Edge edge, QQuickItem* parent) : TabBarOwner(parent), edge_(edge)
{
    connect(tabs(), &QAbstractItemModel::rowsInserted, this, &EdgeBarItem::countChanged);
    connect(tabs(), &QAbstractItemModel::rowsRemoved, this, &EdgeBarItem::countChanged);
}

void EdgeBarItem::show(bool shown, double greatestNameWidth)
{
    if (shown_ == shown && greatestNameWidth_ == greatestNameWidth) return;
    shown_ = shown;
    greatestNameWidth_ = greatestNameWidth;
    emit shownChanged();
}

QRect EdgeBarItem::barRectGlobal() const
{
    return shown_ && area_ && area_->isVisible() ? globalRect(area_) : QRect();
}

QRectF EdgeBarItem::entryInScene(QUuid tab) const
{
    QRectF place;
    if (shown_ && view_ && view_->isVisible())
        QMetaObject::invokeMethod(view_, "entry", qReturnArg(place), tabs()->number(tab));
    return place;
}

} // namespace window_system::quick
