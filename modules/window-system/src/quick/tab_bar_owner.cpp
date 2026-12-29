// SPDX-License-Identifier: MIT
#include "tab_bar_owner.hpp"

#include <utility>

namespace window_system::quick {

QRect TabBarOwner::globalRect(const QQuickItem* item)
{
    return QRectF(item->mapToGlobal(QPointF()), item->size()).toRect();
}

void TabBarOwner::setCurrent(QUuid tab)
{
    if (current_ == tab) return;
    current_ = tab;
    emit currentChanged();
}

int TabBarOwner::currentNumber() const
{
    const auto& guest = tabs_->guest();
    return tabs_->number(guest && !guest->head ? guest->id : current_);
}

void TabBarOwner::setBusy(bool busy)
{
    if (std::exchange(busy_, busy) != busy) emit busyChanged();
}

void TabBarOwner::carryGuest(const TabRow& guest, QPoint global)
{
    if (tabs_->guest()) {
        emit guestMoved(global);
        return;
    }
    const int number = tabs_->welcome(guest);
    emit guestCame(number, global);
    emit currentChanged();
}

TabSpot TabBarOwner::dropGuest(QUuid now)
{
    spot_.reset();
    emit guestDropped();
    if (!tabs_->guest()->head) current_ = now;
    tabs_->adoptGuest(now);
    return spot_.value_or(TabSpot{});
}

void TabBarOwner::dismissGuest()
{
    if (!tabs_->guest()) return;
    emit guestLeft();
    tabs_->dismissGuest();
    emit currentChanged();
}

bool TabBarOwner::scrollBar(QPoint global, qreal distance, bool smooth)
{
    if (!barRectGlobal().contains(global)) return false;
    scrolled_ = false;
    emit scrolled(global, distance, smooth);
    return scrolled_;
}

void TabBarOwner::ask(Ask what, int tab, QRectF where)
{
    const QRect rect = where.isEmpty() ? QRect(where.topLeft().toPoint(), QSize()) : where.toRect();
    emit asked(what, tabs_->id(tab), rect);
}

void TabBarOwner::drop(int tab, int before, bool pinned, int folder)
{
    const TabSpot spot{tabs_->id(before), pinned, tabs_->id(folder)};
    const auto id = tabs_->id(tab);
    if (tabs_->guest() && tabs_->rows().last().id == id) spot_ = spot;
    else emit dropped(id, spot);
}

} // namespace window_system::quick
