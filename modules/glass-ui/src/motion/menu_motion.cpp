// SPDX-License-Identifier: MIT
#include "menu_motion.hpp"

#include <algorithm>
#include <array>

namespace glass_ui {
namespace {

constexpr Spring opening{0.35, 0.75};
constexpr Spring closing{0.49, 0.8};
// The later steps of both, in seconds from the start.
constexpr double fallEnds = 0.07;
constexpr double openingClears = 0.084;
constexpr double closingClears = 0.07;
constexpr double buttonSettles = 0.105;
constexpr double openingParts = 0.21;
constexpr double closingParts = 0.07;

double between(double from, double to, double part)
{
    return from + (to - from) * std::clamp(part, 0.0, 1.0);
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
    fall.jump(0);
}

void MenuMotion::Blob::advance(double seconds)
{
    for (Moving* moving : {&x, &y, &width, &height, &scale, &radius, &fall})
        moving->state.advance(moving->spring, seconds);
}

bool MenuMotion::Blob::settled() const
{
    const std::array lengths{&x, &y, &width, &height, &radius, &fall};
    return scale.settled(0.001) && std::all_of(lengths.begin(), lengths.end(), [](const Moving* moving) { return moving->settled(0.1); });
}

MenuMotion::Drop MenuMotion::Blob::drop() const
{
    const double size = std::max(0.0, scale.state.value);
    const double w = std::max(0.0, width.state.value);
    const double h = std::max(0.0, height.state.value);
    QRectF rect(0, 0, w * size, h * size);
    rect.moveCenter({x.state.value, y.state.value + size * fall.state.value});
    return {rect, std::clamp(radius.state.value, 0.0, std::min(w, h) / 2) * size, size};
}

void MenuMotion::setPlaces(const QRectF& button, const QRectF& menu, double corner)
{
    if (button == buttonPlace_ && menu == menuPlace_ && corner == corner_)
        return;
    buttonPlace_ = button;
    menuPlace_ = menu;
    corner_ = corner;
    if (settled_) {
        menu_.jump(open_ ? openMenu() : collapsedMenu());
        button_.jump(open_ ? swallowedButton() : restingButton());
    } else {
        // On the way the new place is only a new target.
        menu_.to(open_ ? openMenu() : collapsedMenu(), open_ ? opening : closing);
        button_.to(open_ ? swallowedButton() : restingButton(), open_ ? opening : closing);
    }
}

MenuMotion::Shape MenuMotion::collapsedMenu() const
{
    const double width = menuPlace_.width();
    const double longest = std::max({width, menuPlace_.height(), 1.0});
    const double scale = std::min(buttonPlace_.width(), buttonPlace_.height()) * 0.5 / longest;
    return {buttonPlace_.center(), {width, width}, scale, width / 2};
}

MenuMotion::Shape MenuMotion::openMenu() const
{
    return {menuPlace_.center(), menuPlace_.size(), 1, corner_};
}

MenuMotion::Shape MenuMotion::restingButton() const
{
    return {buttonPlace_.center(), buttonPlace_.size(), 1, std::min(buttonPlace_.width(), buttonPlace_.height()) / 2};
}

MenuMotion::Shape MenuMotion::swallowedButton() const
{
    const double side = std::min(buttonPlace_.width(), buttonPlace_.height());
    return {buttonPlace_.center() * 0.75 + menuPlace_.center() * 0.25, {side, side}, 0.25, side / 2};
}

// The menu drops away from its button and swings back.
double MenuMotion::fall() const
{
    const double length = 80 * between(0.5, 1, (menuPlace_.height() - 60) / 140);
    return menuPlace_.center().y() >= buttonPlace_.center().y() ? length : -length;
}

void MenuMotion::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    settled_ = false;
    time_ = 0;
    const Spring& way = open ? opening : closing;
    if (still_) {
        constexpr Spring fade{0.2, 1};
        menu_.jump(openMenu());
        button_.jump(restingButton());
        menuShown_.to(open ? 1 : 0, fade);
        buttonShown_.to(open ? 0 : 1, fade);
        for (Moving* moving : {&blur_, &merge_})
            moving->jump(0);
        zoom_.jump(1);
        return;
    }
    menuShown_.to(open ? 1 : 0, way);
    buttonShown_.to(open ? 0 : 1, way);
    menu_.to(open ? openMenu() : collapsedMenu(), way);
    if (open)
        menu_.radius.to(menuPlace_.width(), way); // round until it has left the button
    button_.to(open ? swallowedButton() : restingButton(), way);
    menu_.fall.to(fall(), {0.14, 1});
    if (!open)
        button_.fall.to(-fall() / 2, way);
    // Low menus would melt away whole in all of it.
    merge_.to(20 * std::clamp(menuPlace_.height() / 64, 0.0, 1.0), {0.07, 1});
    blur_.to(4, {0.21, 1});
    zoom_.to(between(1.65, 1.2, (menuPlace_.height() - 215) / 305), {0.21, 1});
}

// Takes the steps that lie between the time before and `time`.
void MenuMotion::reach(double time)
{
    const auto passes = [&](double step) { return time_ < step && time >= step; };
    const Spring& way = open_ ? opening : closing;
    if (passes(fallEnds)) {
        menu_.fall.to(0, way);
        if (open_)
            menu_.radius.to(corner_, way);
    }
    if (passes(open_ ? openingClears : closingClears)) {
        blur_.to(0, {0.315, 0.8});
        zoom_.to(1, {0.315, 0.8});
    }
    if (passes(open_ ? openingParts : closingParts))
        merge_.to(0, {0.42, 1});
    if (!open_ && passes(buttonSettles))
        button_.fall.to(0, way);
    time_ = time;
}

void MenuMotion::advance(double seconds)
{
    if (settled_)
        return;
    menu_.advance(seconds);
    button_.advance(seconds);
    const std::array others{&menuShown_, &buttonShown_, &blur_, &zoom_, &merge_};
    for (Moving* moving : others)
        moving->state.advance(moving->spring, seconds);
    if (!still_)
        reach(time_ + seconds);
    if ((!still_ && time_ < openingParts) || !menu_.settled() || !button_.settled()
        || !std::all_of(others.begin(), others.end(), [](const Moving* moving) { return moving->settled(0.005); }))
        return;
    settled_ = true;
    menu_.jump(open_ ? openMenu() : collapsedMenu());
    button_.jump(open_ ? swallowedButton() : restingButton());
    for (Moving* moving : others)
        moving->state.finish();
}

double MenuMotion::blur() const
{
    return std::max(0.0, blur_.state.value) + (still_ ? 0 : 4 * std::max(0.0, 1 - menuShown_.state.value));
}

} // namespace glass_ui
