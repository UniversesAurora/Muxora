// SPDX-License-Identifier: MIT
#include "wheel_scroll.hpp"

#include <QGuiApplication>
#include <QStyleHints>
#include <QWheelEvent>
#include <QtQuick/private/qquickflickable_p.h>
#include <algorithm>

namespace glass_ui {
namespace {

constexpr double kLine = 100.0 / 3; // as in Chromium

} // namespace

WheelScroll::WheelScroll(QObject* parent)
    : QObject(parent)
{
    connect(&motion_, &WheelMotion::moved, this, [this](double to) {
        // Something else has moved it: a key, the knob of its bar, a finger.
        if (!view_ || at() != left_)
            motion_.stop();
        else
            moveTo(to);
    });
}

QQuickItem* WheelScroll::view() const { return view_; }

void WheelScroll::setView(QQuickItem* view)
{
    auto* flickable = qobject_cast<QQuickFlickable*>(view);
    if (flickable == view_)
        return;
    if (view_)
        view_->removeEventFilter(this);
    view_ = flickable;
    if (view_)
        view_->installEventFilter(this);
    emit viewChanged();
}

bool WheelScroll::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::Wheel || watched != view_ || !view_->isInteractive())
        return false;
    const auto& wheel = static_cast<const QWheelEvent&>(*event);
    // A touch pad that says how far is followed by the view itself, unless
    // vertical turns are mapped onto a horizontal-only view.
    if (!wheel.pixelDelta().isNull()) {
        if (orientation_ != Qt::Horizontal || !takesVertical_ || wheel.pixelDelta().x() != 0 || wheel.pixelDelta().y() == 0)
            return false;
        const auto [least, most] = range();
        const double before = at();
        const double next = std::clamp(before - wheel.pixelDelta().y(), least, most);
        if (next == before)
            return false;
        motion_.stop();
        moveTo(next);
        event->accept();
        return true;
    }
    if (!turn(wheel))
        return false;
    event->accept();
    return true;
}

// False if it cannot go further: what the view lies in may.
bool WheelScroll::turn(const QWheelEvent& event)
{
    const bool column = orientation_ == Qt::Vertical;
    const int delta = column ? event.angleDelta().y()
                             : event.angleDelta().x() != 0 ? event.angleDelta().x()
                             : takesVertical_ ? event.angleDelta().y() : 0;
    const double turns = delta / double(QWheelEvent::DefaultDeltasPerStep);
    if (turns == 0)
        return false;
    const auto [least, most] = range();
    const double extent = column ? view_->height() : view_->width();
    const int lines = QGuiApplication::styleHints()->wheelScrollLines();
    const double step = lines < 0 ? extent : lines * kLine; // Windows can turn whole pages.
    left_ = at();
    return motion_.turn(-turns * step, left_, least, most);
}

WheelScroll::Range WheelScroll::range() const
{
    const bool column = orientation_ == Qt::Vertical;
    const double least = column ? view_->originY() - view_->topMargin() : view_->originX() - view_->leftMargin();
    const double most = column ? view_->originY() + view_->contentHeight() + view_->bottomMargin() - view_->height()
                               : view_->originX() + view_->contentWidth() + view_->rightMargin() - view_->width();
    return {least, std::max(least, most)};
}

double WheelScroll::at() const { return orientation_ == Qt::Vertical ? view_->contentY() : view_->contentX(); }

void WheelScroll::moveTo(double place)
{
    // A list only guesses its length before it has made all its rows.
    const auto [least, most] = range();
    place = std::clamp(place, least, most);
    if (orientation_ == Qt::Vertical)
        view_->setContentY(place);
    else
        view_->setContentX(place);
    left_ = at();
}

} // namespace glass_ui
