// SPDX-License-Identifier: MIT
#include "menu_motion.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace glass_ui {
namespace {

constexpr Spring opening{0.35, 0.75};
constexpr Spring closing{0.49, 0.8};
constexpr Spring fading{0.35, 0.85};
constexpr Spring crossing{0.21, 1}; // of the two glasses
constexpr Spring lensOn{0.21, 1};
constexpr Spring lensOff{0.315, 0.8};
constexpr Spring parting{0.42, 1};

// The later steps, in seconds from the start, as they come in iOS.
constexpr double openingUnfolds = 0.085;
constexpr double openingClears = 0.099;
constexpr double openingParts = 0.225;
constexpr double closingTurns = 0.07;
constexpr double buttonTurns = 0.1175;

double between(double from, double to, double part)
{
    return std::lerp(from, to, std::clamp(part, 0.0, 1.0));
}

double shortSide(const QRectF& rect)
{
    return std::min(rect.width(), rect.height());
}

} // namespace

void MenuMotion::Moving::to(double target, const Spring& way)
{
    state.target = target;
    spring = way;
}

void MenuMotion::Blob::to(const Shape& shape, const Spring& way)
{
    x.to(shape.middle.x(), way);
    y.to(shape.middle.y(), way);
    width.to(shape.size.width(), way);
    height.to(shape.size.height(), way);
    scale.to(shape.scale, way);
    radius.to(shape.radius, way);
}

void MenuMotion::Blob::jump(const Shape& shape)
{
    x.jump(shape.middle.x());
    y.jump(shape.middle.y());
    width.jump(shape.size.width());
    height.jump(shape.size.height());
    scale.jump(shape.scale);
    radius.jump(shape.radius);
    kick.jump(0);
}

void MenuMotion::Blob::advance(double seconds)
{
    for (Moving* moving : {&x, &y, &width, &height, &scale, &radius, &kick})
        moving->state.advance(moving->spring, seconds);
}

bool MenuMotion::Blob::settled() const
{
    const std::array lengths{&x, &y, &width, &height, &radius, &kick};
    return scale.settled(0.001) && std::ranges::all_of(lengths, [](const Moving* moving) { return moving->settled(0.1); });
}

MenuMotion::Drop MenuMotion::Blob::drop() const
{
    const double size = std::max(0.001, scale.state.value);
    const double w = std::max(0.0, width.state.value);
    const double h = std::max(0.0, height.state.value);
    QRectF rect(0, 0, w * size, h * size);
    rect.moveCenter({x.state.value, y.state.value + size * kick.state.value});
    return {rect, std::clamp(radius.state.value, 0.0, std::min(w, h) / 2) * size, size};
}

MenuMotion::Drop MenuMotion::menu() const
{
    Drop drop = menu_.drop();
    const double part = std::clamp(menuShown_.state.value, 0.0, 1.0);
    drop.glass = std::clamp(menuLayer_.state.value * menuStays_.state.value, 0.0, 1.0);
    drop.shown = part * drop.glass;
    drop.blur = contentBlur(part, drop.scale);
    return drop;
}

MenuMotion::Drop MenuMotion::button() const
{
    Drop drop = button_.drop();
    const double part = 1 - std::clamp(menuShown_.state.value, 0.0, 1.0);
    drop.glass = 1 - std::clamp(menuLayer_.state.value, 0.0, 1.0);
    drop.shown = part * drop.glass;
    drop.blur = contentBlur(part, drop.scale);
    return drop;
}

// Of its own while it fades, and that of the lens over it.
double MenuMotion::contentBlur(double part, double scale) const
{
    return std::hypot(4 * (1 - part), std::max(0.0, lensBlur_.state.value) / (scale * lensScale_.state.value));
}

void MenuMotion::setPlaces(const QRectF& button, const QRectF& menu, double corner)
{
    if (button == buttonPlace_ && menu == menuPlace_ && corner == corner_)
        return;
    buttonPlace_ = button;
    menuPlace_ = menu;
    corner_ = corner;
    if (settled_) {
        rest(open_);
    } else if (fromRest_ && time_ == 0) {
        // A menu gets its size only once it is open.
        rest(!open_);
        begin();
    } else {
        aim();
    }
}

void MenuMotion::rest(bool open)
{
    menu_.jump(open ? openMenu() : collapsedMenu());
    button_.jump(open ? swallowedButton() : restingButton());
}

void MenuMotion::aim()
{
    const Spring& way = open_ ? opening : closing;
    menu_.to(open_ ? openMenu() : collapsedMenu(), way);
    if (open_ && time_ < openingUnfolds)
        menu_.radius.to(menuPlace_.width(), way); // round until it has left the button
    button_.to(open_ ? swallowedButton() : restingButton(), way);
}

MenuMotion::Shape MenuMotion::collapsedMenu() const
{
    const double width = menuPlace_.width();
    const double longest = std::max({width, menuPlace_.height(), 1.0});
    return {buttonPlace_.center(), {width, width}, shortSide(buttonPlace_) * 0.5 / longest, width / 2};
}

MenuMotion::Shape MenuMotion::openMenu() const
{
    return {menuPlace_.center(), menuPlace_.size(), 1, corner_};
}

MenuMotion::Shape MenuMotion::restingButton() const
{
    return {buttonPlace_.center(), buttonPlace_.size(), 1, shortSide(buttonPlace_) / 2};
}

MenuMotion::Shape MenuMotion::swallowedButton() const
{
    const double side = shortSide(buttonPlace_);
    return {buttonPlace_.center() * 0.75 + menuPlace_.center() * 0.25, {side, side}, 0.25, side / 2};
}

// The menu is thrown away from its button and swings back.
double MenuMotion::kick() const
{
    const double length = 80 * between(0.5, 1, (menuPlace_.height() - 60) / 140);
    return menuPlace_.center().y() >= buttonPlace_.center().y() ? length : -length;
}

void MenuMotion::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    fromRest_ = settled_;
    settled_ = false;
    time_ = 0;
    begin();
}

void MenuMotion::begin()
{
    if (still_) {
        menu_.jump(openMenu());
        button_.jump(restingButton());
        menuShown_.jump(open_ ? 1 : 0);
        menuStays_.jump(1);
        menuLayer_.to(open_ ? 1 : 0, crossing);
        return;
    }
    if (open_ && fromRest_) {
        button_.scale.jump(pressedScale_);
        lensHeight_.jump(20);
        menuStays_.jump(1);
    }
    aim();
    const Spring& way = open_ ? opening : closing;
    menuShown_.to(open_ ? 1 : 0, way);
    menuLayer_.to(open_ ? 1 : 0, crossing);
    menuStays_.to(open_ ? 1 : 0, fading);
    menu_.kick.to(kick(), {0.14, 1});
    if (!open_)
        button_.kick.to(-kick() / 2, way);
    softness_.to(20, {0.07, 1});
    lensBlur_.to(4, lensOn);
    lensScale_.to(between(1.65, 1.2, (menuPlace_.height() - 215) / 305), lensOn);
    const double strength = 75 * std::min(1.0, shortSide(open_ ? menuPlace_ : buttonPlace_) / 250);
    lensHeight_.to(strength, way);
    lensAmount_.to(-strength, way);
}

// Takes the steps after `from` up to `to`.
void MenuMotion::takeSteps(double from, double to)
{
    const auto reaches = [&](double step) { return from < step && step <= to; };
    const Spring& way = open_ ? opening : closing;
    if (reaches(open_ ? openingUnfolds : closingTurns)) {
        menu_.kick.to(0, way);
        if (open_)
            menu_.radius.to(corner_, way);
    }
    if (reaches(open_ ? openingClears : closingTurns)) {
        lensBlur_.to(0, lensOff);
        lensScale_.to(1, lensOff);
        const Spring flat = open_ ? parting : Spring{0.28, 1};
        lensHeight_.to(0, flat);
        lensAmount_.to(0, flat);
    }
    if (reaches(open_ ? openingParts : closingTurns))
        softness_.to(0, parting);
    if (!open_ && reaches(buttonTurns))
        button_.kick.to(0, way);
}

void MenuMotion::move(double seconds)
{
    menu_.advance(seconds);
    button_.advance(seconds);
    for (Moving* moving : {&menuShown_, &menuLayer_, &menuStays_, &softness_, &lensBlur_, &lensScale_, &lensHeight_, &lensAmount_})
        moving->state.advance(moving->spring, seconds);
}

void MenuMotion::advance(double seconds)
{
    if (settled_)
        return;
    if (still_) {
        move(seconds);
    } else {
        // Every step at its own time, whenever the frames are.
        const double end = time_ + seconds;
        for (double step : {closingTurns, openingUnfolds, openingClears, buttonTurns, openingParts, end}) {
            const double next = std::min(step, end);
            if (next <= time_)
                continue;
            move(next - time_);
            takeSteps(time_, next);
            time_ = next;
        }
        if (time_ < openingParts)
            return;
    }
    const std::array lengths{&softness_, &lensBlur_, &lensHeight_, &lensAmount_};
    const std::array parts{&menuShown_, &menuLayer_, &menuStays_};
    if (!menu_.settled() || !button_.settled() || !lensScale_.settled(0.001)
        || !std::ranges::all_of(lengths, [](const Moving* moving) { return moving->settled(0.1); })
        || !std::ranges::all_of(parts, [](const Moving* moving) { return moving->settled(0.005); }))
        return;
    settled_ = true;
    rest(open_);
    for (Moving* moving : {&menuShown_, &menuLayer_, &menuStays_, &softness_, &lensBlur_, &lensScale_, &lensHeight_, &lensAmount_})
        moving->state.finish();
}

} // namespace glass_ui
