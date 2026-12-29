// SPDX-License-Identifier: MIT
#include "submenu_motion.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

struct Way {
    Spring growing;
    Spring fading;
};
constexpr Way besideOpening{{0.2, 0.85}, {0.15, 1}};
constexpr Way besideClosing{{0.25, 1}, {0.25, 1}};
constexpr Way overOpening{{0.4, 0.85}, {0.2, 1}};
constexpr Way overClosing{{0.4, 1}, {0.5, 1}};

// Beside the menu.
constexpr double smallest = 0.2;
constexpr double largest = 0.99; // also at rest
constexpr double lowest = 44;
constexpr double hingeX = 5; // from the edge at the menu
constexpr double hingeY = 10.6; // from the top of the row

const Way& wayOf(bool over, bool open)
{
    if (over)
        return open ? overOpening : overClosing;
    return open ? besideOpening : besideClosing;
}

} // namespace

void SubmenuMotion::setPlaces(const QRectF& menu, const QRectF& row)
{
    menu_ = menu;
    row_ = row;
}

void SubmenuMotion::setStill(bool still)
{
    if (still_ == still)
        return;
    still_ = still;
    if (still_ && !settled_)
        finishImmediate();
}

void SubmenuMotion::finishImmediate()
{
    const double end = open_ ? 1.0 : 0.0;
    grown_ = {end, 0, end};
    height_ = {end, 0, end};
    shown_ = {end, 0, end};
    lead_ = {};
    settled_ = true;
}

void SubmenuMotion::setOpen(bool open)
{
    if (open == open_)
        return;
    open_ = open;
    if (still_) {
        finishImmediate();
        return;
    }
    if (open && settled_)
        grown_ = height_ = shown_ = lead_ = {};
    settled_ = false;
    grown_.target = shown_.target = lead_.target = open ? 1 : 0;
    if (open)
        height_.target = 1;
}

void SubmenuMotion::advance(double seconds)
{
    if (settled_)
        return;
    if (still_) {
        finishImmediate();
        return;
    }
    const Way& way = wayOf(over_, open_);
    grown_.advance(way.growing, seconds);
    height_.advance(besideOpening.growing, seconds);
    shown_.advance(way.fading, seconds);
    lead_.advance(way.growing, seconds);
    const double tolerance = 0.1 / std::max({menu_.width(), menu_.height(), 1.0});
    if (!grown_.settled(way.growing, tolerance) || !height_.settled(besideOpening.growing, tolerance) || !shown_.settled(way.fading, 0.005))
        return;
    settled_ = true;
    for (SpringState* state : {&grown_, &height_, &shown_})
        state->finish();
    lead_ = {}; // On the way back the top keeps to the rest.
}

double SubmenuMotion::scale() const
{
    if (over_ || still_)
        return 1;
    return std::lerp(smallest, largest, grown_.value);
}

QRectF SubmenuMotion::rect() const
{
    if (still_)
        return menu_;
    if (over_) {
        const auto between = [this](double row, double menu) { return std::lerp(row, menu, grown_.value); };
        const double y = std::lerp(menu_.y(), row_.y(), (1 - grown_.value) * (1 - lead_.value));
        return {between(row_.x(), menu_.x()), y,
                std::max(0.0, between(row_.width(), menu_.width())), std::max(0.0, between(row_.height(), menu_.height()))};
    }
    const bool leftwards = row_.center().x() > menu_.center().x();
    const double size = scale();
    const double height = std::lerp(std::min(lowest, menu_.height()), menu_.height(), height_.value);
    const double x = leftwards ? menu_.width() - hingeX : hingeX;
    // The point that stays also moves down as the menu gets higher.
    const double y = (row_.y() + hingeY - menu_.y()) * (1 + height / std::max(menu_.height(), 1.0));
    return {menu_.topLeft() + QPointF(x, y) * (1 - size), QSizeF(menu_.width(), height) * size};
}

} // namespace glass_ui
