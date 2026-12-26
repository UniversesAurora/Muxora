// SPDX-License-Identifier: MIT
#include "tab_motion.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {

namespace {
constexpr double kPixels = 0.05;
constexpr double kFade = 0.004;

void shiftTo(SpringState& state, double target)
{
    state.value += target - state.target;
    state.target = target;
}
} // namespace

void RectMotion::jump(const QRectF& rect)
{
    x = {rect.x(), 0, rect.x()};
    y = {rect.y(), 0, rect.y()};
    width = {rect.width(), 0, rect.width()};
    height = {rect.height(), 0, rect.height()};
}

void RectMotion::aim(const QRectF& rect)
{
    x.target = rect.x();
    y.target = rect.y();
    width.target = rect.width();
    height.target = rect.height();
}

void RectMotion::shift(const QRectF& rect)
{
    shiftTo(x, rect.x());
    shiftTo(y, rect.y());
    shiftTo(width, rect.width());
    shiftTo(height, rect.height());
}

void RectMotion::advance(double seconds)
{
    for (SpringState* state : {&x, &y, &width, &height})
        state->advance(kTabSpring, seconds);
}

bool RectMotion::settled(double tolerance) const
{
    return std::ranges::all_of(std::initializer_list<const SpringState*>{&x, &y, &width, &height},
                               [&](const SpringState* state) { return state->settled(kTabSpring, tolerance); });
}

void TabMotion::appear(const QRectF& rect, bool fades)
{
    rect_.jump(rect);
    hopping_ = false;
    hop_ = {1, 0, 1};
    shown_ = {fades ? 0.0 : 1.0, 0, 1};
}

void TabMotion::hop(const QRectF& rect)
{
    if (!hopping_) {
        // From however much there is to see of it now.
        const double seen = std::abs(2 * hop_.value - 1);
        hop_ = {(1 - seen) / 2, 0, 1};
        hopping_ = true;
    }
    later(rect);
}

void TabMotion::later(const QRectF& rect)
{
    nextX_ = rect.x();
    nextWidth_ = rect.width();
    rect_.y.target = rect.y();
    rect_.height.target = rect.height();
}

QRectF TabMotion::end() const
{
    const QRectF end = rect_.end();
    return hopping_ ? QRectF(nextX_, end.y(), nextWidth_, end.height()) : end;
}

double TabMotion::opacity() const
{
    return std::clamp(shown_.value, 0.0, 1.0) * std::clamp(std::abs(2 * hop_.value - 1), 0.0, 1.0);
}

void TabMotion::advance(double seconds)
{
    rect_.advance(seconds);
    shown_.advance(kTabSpring, seconds);
    hop_.advance(kTabSpring, seconds);
    if (hopping_ && hop_.value >= 0.5) {
        hopping_ = false;
        rect_.x = {nextX_, 0, nextX_};
        rect_.width = {nextWidth_, 0, nextWidth_};
    }
    if (shown_.settled(kTabSpring, kFade))
        shown_.finish();
}

bool TabMotion::settled() const
{
    return !hopping_ && rect_.settled(kPixels) && shown_.settled(kTabSpring, kFade) && hop_.settled(kTabSpring, kFade);
}

void TabMotion::finish()
{
    if (hopping_) {
        hopping_ = false;
        rect_.x.target = nextX_;
        rect_.width.target = nextWidth_;
    }
    rect_.finish();
    shown_.finish();
    hop_.finish();
}

} // namespace glass_ui
