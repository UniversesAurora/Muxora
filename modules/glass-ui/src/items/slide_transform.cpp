// SPDX-License-Identifier: MIT
#include "slide_transform.hpp"

#include <QMatrix4x4>

namespace glass_ui {

SlideTransform::SlideTransform(QObject* parent)
    : QQuickTransform(parent)
    , ticker_(this, [this](double seconds) {
        motion_.advance(seconds, position_, held_);
        if (motion_.settled())
            ticker_.stop();
        update();
    })
{
}

void SlideTransform::setHeld(bool held)
{
    if (held == held_)
        return;
    held_ = held;
    ticker_.start();
    emit heldChanged();
}

void SlideTransform::setPosition(const QPointF& position)
{
    if (position == position_)
        return;
    position_ = position;
    if (held_)
        ticker_.start();
    emit positionChanged();
}

void SlideTransform::setSize(const QSizeF& size)
{
    if (size == size_)
        return;
    size_ = size;
    motion_.setSize(size);
    emit sizeChanged();
}

void SlideTransform::applyTo(QMatrix4x4* matrix) const
{
    const QPointF scale = motion_.scale();
    const QPointF shift = motion_.translation();
    const double x = size_.width() / 2;
    const double y = size_.height() / 2;
    matrix->translate(float(x + shift.x()), float(y + shift.y()));
    matrix->scale(float(scale.x()), float(scale.y()));
    matrix->translate(float(-x), float(-y));
}

} // namespace glass_ui
