// SPDX-License-Identifier: MIT
#include "submenu_morph.hpp"

namespace glass_ui {

SubmenuMorph::SubmenuMorph(QObject* parent)
    : Morph(motion_, parent)
{
}

void SubmenuMorph::place()
{
    motion_.setPlaces(toPoints(menuPlace_), toPoints(rowPlace_));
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

void SubmenuMorph::setOver(bool over)
{
    if (over == over_)
        return;
    over_ = over;
    motion_.setOver(over);
    emit overChanged();
    emit moved();
}

} // namespace glass_ui
