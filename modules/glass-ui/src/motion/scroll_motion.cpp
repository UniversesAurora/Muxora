// SPDX-License-Identifier: MIT
#include "scroll_motion.hpp"

#include <QPointF>
#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

constexpr double kSecondsPerPixel = 0.0015;
constexpr double kShortest = 0.2;
constexpr double kLongest = 0.5;

// Starts with the slope, and slows down from there.
QEasingCurve impulse(double slope)
{
    const double x = slope > 4 ? 1 / slope : 0.25;
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment({x, x * slope}, {0, 1}, {1, 1});
    return curve;
}

} // namespace

void ScrollMotion::scrollBy(double distance, double from, double least, double most, double grid)
{
    Q_ASSERT(least <= most);
    const bool goesOn = running_ && distance * (to_ - from_) > 0;
    double to = (goesOn ? to_ : from) + distance;
    if (grid > 0)
        to = std::round(to / grid) * grid;
    to = std::clamp(to, least, most);
    const double way = to - from;
    if (std::abs(way) < 0.01) {
        stop();
        return;
    }
    // The time since the last frame belongs to the way as well: `seconds_`
    // starts at that frame, however many turns come before the next one.
    const double duration = std::clamp(std::abs(way) * kSecondsPerPixel, kShortest, kLongest);
    curve_ = impulse(goesOn ? std::max(0.0, speed() * duration / way) : 0);
    from_ = from;
    to_ = to;
    seconds_ = 0;
    duration_ = duration;
    running_ = true;
}

double ScrollMotion::advance(double seconds)
{
    seconds_ += seconds;
    running_ = running_ && seconds_ < duration_;
    return running_ ? from_ + (to_ - from_) * curve_.valueForProgress(seconds_ / duration_) : to_;
}

double ScrollMotion::speed() const
{
    const double at = seconds_ / duration_;
    const double before = std::max(0.0, at - 0.0001);
    const double after = std::min(1.0, at + 0.0001);
    return (curve_.valueForProgress(after) - curve_.valueForProgress(before)) / (after - before) * (to_ - from_) / duration_;
}

} // namespace glass_ui
