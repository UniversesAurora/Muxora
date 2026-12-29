// SPDX-License-Identifier: MIT
#include "morph.hpp"

namespace glass_ui {

Morph::Morph(OpeningMotion& motion, QObject* parent)
    : QObject(parent)
    , motion_(motion)
    , ticker_(this, [this](double seconds) { advance(seconds); })
{
}

void Morph::setUnit(double unit)
{
    if (unit == unit_)
        return;
    unit_ = unit;
    emit unitChanged();
    place();
}

void Morph::setStill(bool still)
{
    if (still == still_)
        return;
    still_ = still;
    motion_.setStill(still);
    if (motion_.settled()) {
        ticker_.stop();
        setMoving(false);
    }
    emit stillChanged();
    emit moved();
}

void Morph::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    motion_.setOpen(open);
    if (motion_.settled()) {
        ticker_.stop();
        setMoving(false);
        emit moved();
    } else {
        ticker_.start();
        setMoving(true);
    }
    emit openChanged();
}

void Morph::finish()
{
    if (moving_)
        advance(10); // longer than any way takes
}

void Morph::advance(double seconds)
{
    motion_.advance(seconds);
    emit moved();
    if (motion_.settled()) {
        ticker_.stop();
        setMoving(false);
    }
}

void Morph::setMoving(bool moving)
{
    if (moving == moving_)
        return;
    moving_ = moving;
    emit movingChanged();
}

} // namespace glass_ui
