#include "cursor_animation.hpp"

#include <QEasingCurve>
#include <QLineF>
#include <algorithm>
#include <cmath>

namespace terminal_view::detail {
namespace {

// As VS Code has them: viewCursors.css.
constexpr int halvesUntilSteady = 20;
constexpr double slideSeconds = 0.08;

// Of the trail: its front keeps close to the cursor, and its end takes longer.
// The times are those after which a third of the way is left.
constexpr double frontSeconds = 0.015;
constexpr double endSeconds = 0.06;
// Typing and small steps leave none, or it would flicker all the time.
constexpr int stepsWithoutTrail = 2;

QEasingCurve cubicBezier(QPointF first, QPointF second)
{
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment(first, second, {1, 1});
    return curve;
}

// "ease-in-out" and "ease" of CSS.
double easeInOut(double progress)
{
    static const QEasingCurve curve = cubicBezier({0.42, 0}, {0.58, 1});
    return curve.valueForProgress(progress);
}

double ease(double progress)
{
    static const QEasingCurve curve = cubicBezier({0.25, 0.1}, {0.25, 1});
    return curve.valueForProgress(progress);
}

Corners cornersOf(const QRectF& area)
{
    return {area.topLeft(), area.topRight(), area.bottomLeft(), area.bottomRight()};
}

QPointF middleOf(const Corners& corners)
{
    return (corners[0] + corners[1] + corners[2] + corners[3]) / 4;
}

} // namespace

void CursorAnimation::blink(CursorBlink kind, double half)
{
    Q_ASSERT(kind != CursorBlink::Blink && half > 0);
    blink_ = kind;
    half_ = half;
    blinkTime_ = 0;
    blinking_ = true;
}

void CursorAnimation::moveTo(const QRectF& area, const QSizeF& cell, CursorMotion motion)
{
    const QPointF from = area_.topLeft() + slideOffset();
    const QRectF previous = std::exchange(area_, area);
    if (motion != CursorMotion::Trail)
        trail_.reset();
    if (motion != CursorMotion::Slide)
        sliding_ = false;
    switch (motion) {
    case CursorMotion::Jump:
        break;
    case CursorMotion::Slide:
        if (area.topLeft() != previous.topLeft()) {
            slideFrom_ = from - area.topLeft();
            slideTime_ = 0;
            sliding_ = !slideFrom_.isNull();
        }
        break;
    case CursorMotion::Trail: {
        const QPointF way = area.topLeft() - previous.topLeft();
        if (!trail_ && (std::abs(way.x()) > (stepsWithoutTrail + 0.5) * cell.width()
                        || std::abs(way.y()) > (stepsWithoutTrail + 0.5) * cell.height()))
            trail_ = cornersOf(previous);
        break;
    }
    }
}

void CursorAnimation::advance(double seconds)
{
    if (blinking_) {
        blinkTime_ += seconds;
        blinking_ = blinkTime_ < halvesUntilSteady * half_;
    }
    if (sliding_) {
        slideTime_ += seconds;
        sliding_ = slideTime_ < slideSeconds;
    }
    if (!trail_)
        return;
    const Corners target = cornersOf(area_);
    const QPointF way = middleOf(target) - middleOf(*trail_);
    // How far to the front of the movement each corner lies.
    std::array<double, 4> ahead{};
    for (size_t i = 0; i < ahead.size(); ++i)
        ahead[i] = QPointF::dotProduct(target[i] - area_.center(), way);
    const auto [last, first] = std::ranges::minmax(ahead);
    double left = 0;
    for (size_t i = 0; i < ahead.size(); ++i) {
        const double front = first > last ? (ahead[i] - last) / (first - last) : 1;
        const double time = endSeconds + (frontSeconds - endSeconds) * front;
        (*trail_)[i] = target[i] + ((*trail_)[i] - target[i]) * std::exp(-seconds / time);
        left = std::max(left, QLineF((*trail_)[i], target[i]).length());
    }
    if (left < 0.5) // Not to be seen any more.
        trail_.reset();
}

QPointF CursorAnimation::slideOffset() const
{
    return sliding_ ? slideFrom_ * (1 - ease(slideTime_ / slideSeconds)) : QPointF();
}

CursorLook CursorAnimation::look() const
{
    CursorLook look{.offset = slideOffset(), .trail = trail_};
    if (!blinking_)
        return look;
    // There and back again, resting at both ends.
    const int halves = int(blinkTime_ / half_);
    const double within = blinkTime_ / half_ - halves;
    const double time = halves % 2 == 0 ? within : 1 - within;
    const auto gone = [time](double until) { return easeInOut(std::clamp((time - 0.2) / (until - 0.2), 0.0, 1.0)); };
    switch (blink_) {
    case CursorBlink::Blink: break;
    case CursorBlink::Smooth: look.opacity = 1 - gone(0.6); break;
    case CursorBlink::Phase: look.opacity = 1 - gone(0.9); break;
    case CursorBlink::Expand: look.height = 1 - gone(0.8); break;
    }
    return look;
}

} // namespace terminal_view::detail
