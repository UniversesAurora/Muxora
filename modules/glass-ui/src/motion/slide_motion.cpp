// SPDX-License-Identifier: MIT
//
// Follows the flexible glass and the velocity integrator of UiUi, Copyright
// (c) 2026 ktiays, MIT license (third_party/licenses/uiui.txt).
#include "slide_motion.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

// Unchanged between the limits; past them ever less, up to a third of their
// distance.
double softLimit(double value, double low, double high)
{
    if (value >= low && value <= high)
        return value;
    const double reach = (high - low) / 3;
    const double edge = value > high ? high : low;
    return edge + reach * std::tanh(0.55 * (value - edge) / reach);
}

QPointF smooth(const QPointF& before, const QPointF& now)
{
    return 0.7 * before + 0.3 * now;
}

} // namespace

void SlideMotion::rest(const QPointF& position)
{
    movement_ = {position, {}, {}};
    scaleX_ = scaleY_ = {1, 0, 1};
    translationX_ = translationY_ = {};
}

void SlideMotion::advance(double seconds, const QPointF& position, bool held)
{
    // Larger glass is stiffer and may stretch further.
    const double large = std::clamp((std::min(size_.width(), size_.height()) - 37) / 33, 0.0, 1.0);
    const Spring spring{std::lerp(0.444, 0.5, large), std::lerp(0.56, 1.0, large)};

    if (!held || !tracking_ || seconds > 0.05) {
        // Nothing to measure a speed from.
        movement_ = {position, {}, {}};
        tracking_ = held;
    } else {
        const Filtered last = movement_;
        movement_.position = smooth(last.position, position);
        movement_.velocity = smooth(last.velocity, (movement_.position - last.position) / seconds);
        // Of the speed, whichever way it goes.
        const QPointF gained(std::abs(movement_.velocity.x()) - std::abs(last.velocity.x()),
                             std::abs(movement_.velocity.y()) - std::abs(last.velocity.y()));
        movement_.acceleration = smooth(last.acceleration, gained / seconds);
    }

    const double pixels = std::lerp(2.5, 25.0, large);
    const double least = std::lerp(0.9, 0.75, large);
    const double most = std::lerp(1.1, 1.15, large);
    const double force = std::lerp(2000.0, 2500.0, large);
    const auto low = [&](double side) { return std::max(least, 1 - pixels / side); };
    const auto high = [&](double side) { return std::min(most, 1 + pixels / side); };
    const double width = size_.width();
    const double height = size_.height();
    const double x = movement_.acceleration.x() / force;
    const double y = movement_.acceleration.y() / force;
    // Along the movement, and across it.
    const double alongX = softLimit(1 + x * (high(width) - 1), low(width), high(width));
    const double acrossY = softLimit(1 + x * (low(height) - 1), low(height), high(height));
    const double alongY = softLimit(1 + y * (high(height) - 1), low(height), high(height));
    const double acrossX = softLimit(1 + y * (low(width) - 1), low(width), high(width));
    scaleX_.target = alongX + acrossX - 1;
    scaleY_.target = alongY + acrossY - 1;
    // The front stays where it is, the back moves.
    translationX_.target = (1 - alongX) * width / 2 * std::copysign(1.0, movement_.velocity.x());
    translationY_.target = (1 - alongY) * height / 2 * std::copysign(1.0, movement_.velocity.y());

    const double shown = 0.01; // pixels
    settled_ = std::abs(scaleX_.target - 1) * width < shown && std::abs(scaleY_.target - 1) * height < shown;
    for (auto* state : {&scaleX_, &scaleY_, &translationX_, &translationY_}) {
        state->advance(spring, seconds);
        const double tolerance = state == &scaleX_ ? shown / width : state == &scaleY_ ? shown / height : shown;
        settled_ = settled_ && state->settled(spring, tolerance);
    }
    if (settled_)
        rest(position);
}

} // namespace glass_ui
