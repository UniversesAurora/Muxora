// SPDX-License-Identifier: MIT
#include "menu_morph.hpp"

namespace glass_ui {

MenuMorph::MenuMorph(QObject* parent)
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

void MenuMorph::place()
{
    const auto points = [this](const QRectF& rect) { return QRectF(rect.topLeft() / unit_, rect.size() / unit_); };
    motion_.setPlaces(points(buttonPlace_), points(menuPlace_), corner_ / unit_);
    emit placesChanged();
    emit moved();
}

void MenuMorph::setButtonPlace(const QRectF& place)
{
    if (place == buttonPlace_)
        return;
    buttonPlace_ = place;
    this->place();
}

void MenuMorph::setMenuPlace(const QRectF& place)
{
    if (place == menuPlace_)
        return;
    menuPlace_ = place;
    this->place();
}

void MenuMorph::setCorner(double corner)
{
    if (corner == corner_)
        return;
    corner_ = corner;
    place();
}

void MenuMorph::setUnit(double unit)
{
    if (unit == unit_)
        return;
    unit_ = unit;
    place();
}

void MenuMorph::setPressedScale(double scale)
{
    if (scale == pressedScale_)
        return;
    pressedScale_ = scale;
    motion_.setPressedScale(scale);
    emit pressedScaleChanged();
}

void MenuMorph::setStill(bool still)
{
    if (still == still_)
        return;
    still_ = still;
    motion_.setStill(still);
    emit stillChanged();
}

void MenuMorph::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    motion_.setOpen(open);
    ticker_.start();
    setMoving(true);
    emit openChanged();
}

void MenuMorph::setMoving(bool moving)
{
    if (moving == moving_)
        return;
    moving_ = moving;
    emit movingChanged();
}

} // namespace glass_ui
