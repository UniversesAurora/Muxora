// SPDX-License-Identifier: MIT
#include "menu_morph.hpp"

namespace glass_ui {

MenuMorph::MenuMorph(QObject* parent)
    : Morph(motion_, parent)
{
}

void MenuMorph::place()
{
    motion_.setPlaces(toPoints(buttonPlace_), toPoints(menuPlace_), corner_ / unit());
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

void MenuMorph::setPressedScale(double scale)
{
    if (scale == pressedScale_)
        return;
    pressedScale_ = scale;
    motion_.setPressedScale(scale);
    emit pressedScaleChanged();
}

void MenuMorph::setReplacesButton(bool replaces)
{
    if (replaces == replacesButton_)
        return;
    replacesButton_ = replaces;
    motion_.setReplacesButton(replaces);
    emit replacesButtonChanged();
    emit moved();
}

} // namespace glass_ui
