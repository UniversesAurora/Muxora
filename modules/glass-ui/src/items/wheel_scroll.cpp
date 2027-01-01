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
    const bool shift = (wheel.modifiers() & Qt::ShiftModifier) != 0;
    // A touch pad that says how far is followed by the view itself, unless
    // vertical turns are mapped onto a horizontal view or Qt's Flickable would
    // ignore a phase-less or non-synthesized pixelDelta.
    if (!wheel.pixelDelta().isNull()) {
        const bool flickableSkipsPixel = wheel.phase() == Qt::NoScrollPhase || wheel.source() == Qt::MouseEventNotSynthesized;
        const int px = orientation_ == Qt::Vertical
            ? (!shift && flickableSkipsPixel ? wheel.pixelDelta().y() : 0)
            : wheel.pixelDelta().x() != 0
                ? (flickableSkipsPixel ? wheel.pixelDelta().x() : 0)
                : ((takesVertical_ || shift) ? wheel.pixelDelta().y() : 0);
        if (px != 0) {
            const auto [least, most] = range();
            const double before = at();
            const double next = std::clamp(before - px, least, most);
            if (next != before) {
                motion_.stop();
                moveTo(next);
                event->accept();
                return true;
            }
            if (orientation_ == Qt::Horizontal && shift && wheel.pixelDelta().x() == 0) {
                // Stop Flickable from turning a Shift+wheel at the horizontal edge into vertical scroll.
                event->ignore();
                return true;
            }
        }
        return false;
    }
    if (turn(wheel)) {
        event->accept();
        return true;
    }
    // Shift+vertical wheel is meant horizontally; at the horizontal edge let outer views try,
    // without letting this Flickable fall back to vertical scrolling.
    if (orientation_ == Qt::Horizontal && shift && wheel.angleDelta().x() == 0 && wheel.angleDelta().y() != 0) {
        event->ignore();
        return true;
    }
    return false;
}

// False if it cannot go further: what the view lies in may.
bool WheelScroll::turn(const QWheelEvent& event)
{
    const bool shift = (event.modifiers() & Qt::ShiftModifier) != 0;
    const bool column = orientation_ == Qt::Vertical;
    const int delta = column ? (shift ? 0 : event.angleDelta().y())
                             : event.angleDelta().x() != 0 ? event.angleDelta().x()
                             : (takesVertical_ || shift) ? event.angleDelta().y() : 0;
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

void WheelScroll::step(int pages)
{
    if (!view_)
        return;
    motion_.stop();
    const double extent = orientation_ == Qt::Vertical ? view_->height() : view_->width();
    moveTo(at() + pages * std::max(kLine, extent * 0.85));
    if (view_->metaObject()->indexOfMethod("forceLayout()") >= 0)
        QMetaObject::invokeMethod(view_, "forceLayout");
}

} // namespace glass_ui
