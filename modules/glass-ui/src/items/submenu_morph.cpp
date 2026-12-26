// SPDX-License-Identifier: MIT
#include "submenu_morph.hpp"

namespace glass_ui {

SubmenuMorph::SubmenuMorph(QObject* parent)
    : QObject(parent)
    , ticker_(this, [this](double seconds) {
        motion_.advance(seconds);
        emit moved();
        if (motion_.settled()) {
            ticker_.stop();
            setMoving(false);
        }
    })
{
}

QRectF SubmenuMorph::rect() const
{
    const QRectF rect = motion_.rect();
    return {rect.topLeft() * unit_, rect.size() * unit_};
}

void SubmenuMorph::place()
{
    const auto points = [this](const QRectF& rect) { return QRectF(rect.topLeft() / unit_, rect.size() / unit_); };
    motion_.setPlaces(points(menuPlace_), points(rowPlace_));
    emit placesChanged();
    emit moved();
}

void SubmenuMorph::setMenuPlace(const QRectF& place)
{
    if (place == menuPlace_)
        return;
    menuPlace_ = place;
    this->place();
}

void SubmenuMorph::setRowPlace(const QRectF& place)
{
    if (place == rowPlace_)
        return;
    rowPlace_ = place;
    this->place();
}

void SubmenuMorph::setUnit(double unit)
{
    if (unit == unit_)
        return;
    unit_ = unit;
    place();
}

void SubmenuMorph::setOver(bool over)
{
    if (over == over_)
        return;
    over_ = over;
    motion_.setOver(over);
    emit overChanged();
    emit moved();
}

void SubmenuMorph::setStill(bool still)
{
    if (still == still_)
        return;
    still_ = still;
    motion_.setStill(still);
    emit stillChanged();
    emit moved();
}

void SubmenuMorph::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    motion_.setOpen(open);
    ticker_.start();
    setMoving(true);
    emit openChanged();
}

void SubmenuMorph::setMoving(bool moving)
{
    if (moving == moving_)
        return;
    moving_ = moving;
    emit movingChanged();
}

} // namespace glass_ui
