// SPDX-License-Identifier: MIT
#include "press_motion.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace glass_ui {
namespace {

constexpr Spring pressSpring{0.3, 0.62};
constexpr Spring followSpring{0.15, 1};
constexpr Spring lightSpring{0.1, 1};
constexpr Spring fadeSpring{0.5, 1};
constexpr Spring swingSpring{0.574, 0.548};

struct Response {
    double lift;        // added to the longer side
    double stiffness;   // against being pulled
    // How hard it pulls before it has left the glass: a share of that, or for
    // a menu as if every side were this long.
    double inside;
    double wide;
    double narrow;
    double dissipation; // how far the pointer goes before its light weakens
    Spring following;
    Spring back;
};

// Read from the layers of a glass button of iPadOS 27 while it was pressed,
// pulled and released, in sizes from 120 x 44 to 240 x 240. Buttons of a
// desktop are lower than any there: they grow by the same share of their height.
Response responseOf(PressMotion::Kind kind, const QSizeF& size)
{
    if (kind == PressMotion::Kind::Menu)
        return {.lift = 0, .stiffness = 6000, .inside = 40, .wide = 0, .narrow = 0.5, .dissipation = 50, .following = {0.15, 0.5}, .back = {0.6, 0.5}};
    constexpr double button = 44;
    const double shorter = std::min(size.width(), size.height());
    const double large = std::clamp((shorter - button) / 116, 0.0, 1.0);
    const double wide = std::clamp((std::max(size.width(), size.height()) - 120) / 40, 0.0, 1.0);
    return {std::lerp(16 * std::min(shorter / button, 1.0), 4.0, large),
            std::lerp(6000.0, 24000.0, large),
            0.25,
            1 - large,
            std::lerp(0.3, 0.2, large),
            50,
            pressSpring,
            {0.37, std::lerp(0.52, 0.6, wide)}};
}

// Bends off beyond the limits instead of stopping there.
double limited(double scale)
{
    constexpr double least = 0.9;
    constexpr double most = 1.1;
    constexpr double tail = (most - least) / 3;
    const double nearest = std::clamp(scale, least, most);
    return nearest + tail * std::tanh(0.55 * (scale - nearest) / tail);
}

} // namespace

void PressMotion::setSize(const QSizeF& size)
{
    if (size == size_)
        return;
    size_ = size;
    if (pressed_)
        aim();
}

void PressMotion::press(const QPointF& position)
{
    if (wide_.value == 0 && narrow_.value == 0) {
        // The light of the last press is gone: this one starts where it is.
        lightX_ = {position.x(), 0, position.x()};
        lightY_ = {position.y(), 0, position.y()};
        spread_ = {1, 0, 1};
    }
    swing_ = {};
    start_ = position_ = position;
    pressed_ = true;
    aim();
}

void PressMotion::move(const QPointF& position)
{
    position_ = position;
    if (kind_ == Kind::Menu)
        moving_ = true; // aims with every step
    else
        aim();
}

void PressMotion::release()
{
    pressed_ = false;
    aim();
}

void PressMotion::finish()
{
    for (auto* state : {&scaleX_, &scaleY_, &translationX_, &translationY_, &lightX_, &lightY_, &wide_, &narrow_, &spread_, &swing_})
        state->finish();
    moving_ = false;
}

void PressMotion::aim()
{
    moving_ = true;
    const auto response = responseOf(kind_, size_);
    spring_ = response.following;
    // Without a size there is nothing to grow by a share of it.
    if (!pressed_ || size_.isEmpty()) {
        spring_ = response.back;
        spreadSpring_ = fadeSpring;
        scaleX_.target = scaleY_.target = 1;
        translationX_.target = translationY_.target = 0;
        wide_.target = narrow_.target = 0;
        spread_.target = 4;
        return;
    }
    const double longer = std::max(size_.width(), size_.height());
    const double lift = (longer + response.lift) / longer;
    // A pointer inside pulls less hard than one that has left.
    const auto pull = [&](double from, double to, double side) {
        const double total = std::abs(to - from);
        const double inside = std::abs(std::clamp(to, 0.0, side) - from);
        const double share = kind_ == Kind::Menu ? response.inside / side : response.inside;
        return (total - inside + inside * share) / response.stiffness;
    };
    const double pullX = pull(start_.x(), position_.x(), size_.width());
    const double pullY = pull(start_.y(), position_.y(), size_.height());
    scaleX_.target = lift + pullX - pullY;
    scaleY_.target = lift + pullY - pullX;
    translationX_.target = size_.width() * std::copysign(pullX, position_.x() - start_.x());
    translationY_.target = size_.height() * std::copysign(pullY, position_.y() - start_.y());

    lightX_.target = position_.x();
    lightY_.target = position_.y();
    wide_.target = response.wide;
    const QPointF travel = position_ - start_;
    const bool away = std::hypot(travel.x(), travel.y()) > response.dissipation;
    narrow_.target = away ? response.narrow / 2 : response.narrow;
    spread_.target = away ? 2 : 1;
    spreadSpring_ = away ? fadeSpring : lightSpring;
}

// Adds to the targets what comes from the speed of the pointer.
void PressMotion::swing(double seconds)
{
    swing_.target = position_.y() - start_.y();
    swing_.advance(swingSpring, seconds);
    const double before[]{scaleX_.target, scaleY_.target, translationX_.target, translationY_.target};
    aim();
    const double speed = swing_.velocity / 9000;
    const double taller = 1 + 32 * speed / size_.height();
    scaleX_.target = limited(scaleX_.target * (1 - 50 * speed / size_.width()));
    scaleY_.target = limited(scaleY_.target * taller);
    translationY_.target -= 0.7 * size_.height() * (1 - taller);
    // Such a spring also takes over some of the speed of its target.
    const double stiffness = std::pow(2 * std::numbers::pi / spring_.response, 2);
    SpringState* const states[]{&scaleX_, &scaleY_, &translationX_, &translationY_};
    for (int index = 0; index < 4; ++index)
        states[index]->velocity += 0.016 * stiffness * (states[index]->target - before[index]);
}

void PressMotion::advance(double seconds)
{
    if (kind_ == Kind::Menu && pressed_ && !size_.isEmpty()) {
        // Its targets change all the time.
        constexpr double step = 1.0 / 120;
        for (; moving_ && seconds > step; seconds -= step)
            advance(step);
        if (moving_)
            swing(seconds);
    }
    if (!moving_)
        return;
    for (auto* state : {&scaleX_, &scaleY_, &translationX_, &translationY_})
        state->advance(spring_, seconds);
    lightX_.advance(followSpring, seconds);
    lightY_.advance(followSpring, seconds);
    wide_.advance(pressed_ ? lightSpring : fadeSpring, seconds);
    narrow_.advance(spreadSpring_, seconds);
    spread_.advance(spreadSpring_, seconds);
    if (settled())
        finish();
}

bool PressMotion::settled() const
{
    // Hundredths of a pixel, and less than one step of a color.
    const double pixels = 0.01;
    if (kind_ == Kind::Menu && pressed_ && !swing_.settled(swingSpring, 0.1))
        return false;
    return scaleX_.settled(spring_, pixels / std::max(size_.width(), 1.0)) && scaleY_.settled(spring_, pixels / std::max(size_.height(), 1.0))
        && translationX_.settled(spring_, pixels) && translationY_.settled(spring_, pixels)
        && lightX_.settled(followSpring, 0.5) && lightY_.settled(followSpring, 0.5) && wide_.settled(lightSpring, 0.002)
        && narrow_.settled(spreadSpring_, 0.002) && (!pressed_ || spread_.settled(spreadSpring_, 0.01));
}

PressMotion::Light PressMotion::light() const
{
    return {{lightX_.value, lightY_.value},
            std::min(1.5 * std::min(size_.width(), size_.height()), 160.0),
            wide_.value,
            narrow_.value,
            spread_.value};
}

} // namespace glass_ui
