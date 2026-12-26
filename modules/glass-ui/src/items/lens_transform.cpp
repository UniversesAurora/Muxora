// SPDX-License-Identifier: MIT
#include "lens_transform.hpp"

#include <QMatrix4x4>

namespace glass_ui {

LensTransform::LensTransform(QObject* parent)
    : QQuickTransform(parent)
    , ticker_(this, [this](double seconds) {
        motion_.advance(seconds, position_);
        if (motion_.settled())
            ticker_.stop();
        emit moved();
        update();
    })
{
}

void LensTransform::setHeld(bool held)
{
    if (held == held_)
        return;
    held_ = held;
    if (held)
        motion_.hold();
    else
        motion_.release();
    ticker_.start();
    emit heldChanged();
}

void LensTransform::setPosition(const QPointF& position)
{
    if (position == position_)
        return;
    position_ = position;
    if (held_)
        ticker_.start();
    emit positionChanged();
}

void LensTransform::setRestSize(const QSizeF& size)
{
    if (size == restSize_)
        return;
    restSize_ = size;
    motion_.setSizes(restSize_, heldSize_);
    emit sizesChanged();
}

void LensTransform::setHeldSize(const QSizeF& size)
{
    if (size == heldSize_)
        return;
    heldSize_ = size;
    motion_.setSizes(restSize_, heldSize_);
    emit sizesChanged();
}

void LensTransform::setStretches(bool stretches)
{
    if (stretches == stretches_)
        return;
    stretches_ = stretches;
    motion_.setStretches(stretches);
    emit stretchesChanged();
}

void LensTransform::applyTo(QMatrix4x4* matrix) const
{
    const QPointF scale = motion_.scale();
    const QPointF shift = motion_.translation();
    const double x = size().width() / 2;
    const double y = size().height() / 2;
    matrix->translate(float(x + shift.x()), float(y + shift.y()));
    matrix->scale(float(scale.x()), float(scale.y()));
    matrix->translate(float(-x), float(-y));
}

} // namespace glass_ui
