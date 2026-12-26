// SPDX-License-Identifier: MIT
//
// Follows the liquid lens, the flexible glass and the velocity integrator of
// UiUi, Copyright (c) 2026 ktiays, MIT license
// (third_party/licenses/uiui.txt), checked against the layers of the switch
// and the slider of iPadOS 27.3.
#include "lens_motion.hpp"

#include "soft_limit.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

constexpr Spring liftSpring{0.27, 0.625};
constexpr double liftImpulse = 0.032;
constexpr Spring dropSpring{0.5, 0.7};
constexpr double dropImpulse = 0.016;
constexpr Spring whiteSpring{0.4, 1};
constexpr double leastTimeUp = 0.22;

QPointF smooth(const QPointF& before, const QPointF& now)
{
    return 0.7 * before + 0.3 * now;
}

} // namespace

void LensMotion::setSizes(const QSizeF& atRest, const QSizeF& held)
{
    atRest_ = atRest;
    held_ = held;
}

void LensMotion::hold()
{
    released_ = false;
    settled_ = false;
    if (lifted_)
        return;
    lifted_ = true;
    up_ = 0;
    growth_.aim(1, liftSpring, liftImpulse);
    glass_.aim(1, liftSpring, liftImpulse);
}

void LensMotion::release()
{
    if (!lifted_)
        return;
    released_ = true;
    settled_ = false;
}

void LensMotion::lower()
{
    lifted_ = released_ = false;
    growth_.aim(0, dropSpring, dropImpulse);
    glass_.aim(0, whiteSpring);
}

void LensMotion::advance(double seconds, const QPointF& position)
{
    if (released_ && up_ + seconds >= leastTimeUp) {
        const double before = std::max(leastTimeUp - up_, 0.0);
        growth_.advance(liftSpring, before);
        glass_.advance(liftSpring, before);
        lower();
        growth_.advance(dropSpring, seconds - before);
        glass_.advance(whiteSpring, seconds - before);
    } else {
        growth_.advance(lifted_ ? liftSpring : dropSpring, seconds);
        glass_.advance(lifted_ ? liftSpring : whiteSpring, seconds);
    }
    up_ += seconds;

    const bool grown = growth_.settled(lifted_ ? liftSpring : dropSpring, 0.001) && glass_.settled(lifted_ ? liftSpring : whiteSpring, 0.002);
    if (grown) {
        growth_.finish();
        glass_.finish();
    }
    // It also stretches on the way it goes on after the release.
    if (stretches_ && (lifted_ || !grown))
        measure(seconds, position);
    else
        tracking_ = false;
    settled_ = stretch(seconds) && grown && !released_;
}

void LensMotion::measure(double seconds, const QPointF& position)
{
    unmeasured_ += seconds;
    if (!tracking_ || unmeasured_ > 0.05) {
        // Nothing to measure a speed from.
        movement_ = {position, {}, {}};
        tracking_ = true;
        unmeasured_ = 0;
        return;
    }
    // Every measured position counts the same, so there must not be more of
    // them than on an iPad, which draws at most 120 in a second.
    if (unmeasured_ < 0.9 / 120)
        return;
    const Filtered last = movement_;
    movement_.position = smooth(last.position, position);
    movement_.velocity = smooth(last.velocity, (movement_.position - last.position) / unmeasured_);
    // Of the speed, whichever way it goes.
    const QPointF gained(std::abs(movement_.velocity.x()) - std::abs(last.velocity.x()),
                         std::abs(movement_.velocity.y()) - std::abs(last.velocity.y()));
    movement_.acceleration = smooth(last.acceleration, gained / unmeasured_);
    unmeasured_ = 0;
}

// Whether it has its shape back.
bool LensMotion::stretch(double seconds)
{
    const QSizeF size = lifted_ ? held_ : atRest_;
    const double width = size.width();
    const double height = size.height();
    if (size.isEmpty())
        return true;
    // Larger glass is stiffer and may stretch further.
    const double large = std::clamp((std::min(width, height) - 37) / 33, 0.0, 1.0);
    const Spring spring{std::lerp(0.444, 0.5, large), std::lerp(0.56, tracking_ ? 0.9 : 1.0, large)};
    if (tracking_) {
        const double pixels = std::lerp(10.0, 100.0, large);
        const double least = std::lerp(0.9, 0.75, large);
        const double most = std::lerp(1.1, 1.15, large);
        const double force = std::lerp(2000.0, 2500.0, large);
        const auto low = [&](double side) { return std::max(least, 1 - pixels / side); };
        const auto high = [&](double side) { return std::min(most, 1 + pixels / side); };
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
    } else {
        scaleX_.target = scaleY_.target = 1;
        translationX_.target = translationY_.target = 0;
    }

    constexpr double shown = 0.01; // pixels
    bool same = std::abs(scaleX_.target - 1) * width < shown && std::abs(scaleY_.target - 1) * height < shown;
    for (auto* state : {&scaleX_, &scaleY_, &translationX_, &translationY_}) {
        state->advance(spring, seconds);
        same = same && state->settled(spring, state == &scaleX_ ? shown / width : state == &scaleY_ ? shown / height : shown);
    }
    if (same) {
        scaleX_ = scaleY_ = {1, 0, 1};
        translationX_ = translationY_ = {};
        movement_ = {movement_.position, {}, {}};
    }
    return same;
}

} // namespace glass_ui
