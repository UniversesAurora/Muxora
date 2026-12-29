// SPDX-License-Identifier: MIT
#include "strip_item.hpp"
#include "strip_host_item.hpp"

#include <QtMath>

#include <utility>

namespace window_system::quick {

void StripItem::setKind(Kind kind)
{
    if (std::exchange(kind_, kind) != kind) emit kindChanged();
}

void StripItem::setText(const QString& text)
{
    if (std::exchange(text_, text) != text) emit textChanged();
}

StripSize StripItem::size() const
{
    StripSize size{.minimum = qCeil(least_), .natural = qCeil(natural_), .maximum = qCeil(most_),
        .stretch = StripSize::Stretch(stretch_), .keep = keep_, .blank = kind_ == Blank};
    for (const double step : steps_) size.steps.append(qCeil(step));
    return size;
}

void StripItem::setPlace(QRectF place, bool leaps)
{
    if (shown_ && place_ == place) return;
    place_ = place;
    shown_ = true;
    leaps_ = leaps;
    emit placeChanged();
}

void StripItem::hidePlace()
{
    if (std::exchange(shown_, false)) emit placeChanged();
}

void StripItem::setArranging(const Arranging& arranging)
{
    if (std::exchange(arranging_, arranging) == arranging) return;
    emit arrangingChanged();
}

void StripItem::setContent(QObject* content)
{
    content_ = content;
    emit contentChanged();
}

void StripItem::setGround(const QColor& ground)
{
    if (std::exchange(ground_, ground) != ground) emit groundChanged();
}

void StripItem::lift(QPointF press, QPointF at) { host_->lift(*this, press, at); }
void StripItem::carry(QPointF at) { host_->carry(at); }
void StripItem::drop() { host_->endDrag(true); }
void StripItem::putBack() { host_->endDrag(false); }
void StripItem::pull(double width) { host_->pull(id_, width); }
void StripItem::letGo() { host_->endPull(true); }
void StripItem::cancelPull() { host_->endPull(false); }
void StripItem::resetWidth() { host_->resetToolbarWidth(id_); }
void StripItem::showMenu(QQuickItem* button, QQuickItem* face) { host_->showMenu(*this, button, face); }
void StripItem::showContextMenu(QPointF globalPos, QRectF anchorRect, bool byKeyboard)
{
    host_->showContextMenu(*this, globalPos, anchorRect, byKeyboard);
}
void StripItem::run(const QString& command) { host_->run(id_, command); }

} // namespace window_system::quick
