// SPDX-License-Identifier: MIT
#include "press_motion.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

constexpr Spring pressSpring{0.3, 0.62};
constexpr Spring followSpring{0.15, 1};
constexpr Spring lightSpring{0.1, 1};
constexpr Spring fadeSpring{0.5, 1};

struct Response {
    double lift;        // added to the longer side
    double stiffness;   // against being pulled
    double damping;     // of going back
    double wide;
    double narrow;
    double dissipation; // how far the pointer goes before its light weakens
};

// Read from the layers of a glass button of iPadOS 27 while it was pressed,
// pulled and released, in sizes from 120 x 44 to 240 x 240. Buttons of a
// desktop are lower than any there: they grow by the same share of their height.
Response responseOf(const QSizeF& size)
{
    constexpr double button = 44;
    const double shorter = std::min(size.width(), size.height());
    const double large = std::clamp((shorter - button) / 116, 0.0, 1.0);
    const double wide = std::clamp((std::max(size.width(), size.height()) - 120) / 40, 0.0, 1.0);
    return {std::lerp(16 * std::min(shorter / button, 1.0), 4.0, large),
            std::lerp(6000.0, 24000.0, large),
            std::lerp(0.52, 0.6, wide),
            1 - large,
            std::lerp(0.3, 0.2, large),
            50};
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
    start_ = position_ = position;
    pressed_ = true;
    aim();
}

void PressMotion::move(const QPointF& position)
{
    position_ = position;
    aim();
}

void PressMotion::release()
{
    pressed_ = false;
    aim();
}

void PressMotion::finish()
{
    for (auto* state : {&scaleX_, &scaleY_, &translationX_, &translationY_, &lightX_, &lightY_, &wide_, &narrow_, &spread_})
        state->finish();
    moving_ = false;
}

void PressMotion::aim()
{
    moving_ = true;
    const auto response = responseOf(size_);
    spring_ = pressSpring;
    // Without a size there is nothing to grow by a share of it.
    if (!pressed_ || size_.isEmpty()) {
        spring_ = {0.37, response.damping};
        spreadSpring_ = fadeSpring;
        scaleX_.target = scaleY_.target = 1;
        translationX_.target = translationY_.target = 0;
        wide_.target = narrow_.target = 0;
        spread_.target = 4;
        return;
    }
    const double longer = std::max(size_.width(), size_.height());
    const double lift = (longer + response.lift) / longer;
    // A pointer inside pulls a quarter as hard as one that has left.
    const auto pull = [&](double from, double to, double side) {
        const double total = std::abs(to - from);
        const double inside = std::abs(std::clamp(to, 0.0, side) - from);
        return (total - inside) / response.stiffness + inside / (4 * response.stiffness);
    };
    const double pullX = pull(start_.x(), position_.x(), size_.width());
    const double pullY = pull(start_.y(), position_.y(), size_.height());
    scaleX_.target = lift + pullX - pullY;
    scaleY_.target = lift + pullY - pullX;
    translationX_.target = scaleX_.target * size_.width() * std::copysign(pullX, position_.x() - start_.x());
    translationY_.target = scaleY_.target * size_.height() * std::copysign(pullY, position_.y() - start_.y());

    lightX_.target = position_.x();
    lightY_.target = position_.y();
    wide_.target = response.wide;
    const QPointF travel = position_ - start_;
    const bool away = std::hypot(travel.x(), travel.y()) > response.dissipation;
    narrow_.target = away ? response.narrow / 2 : response.narrow;
    spread_.target = away ? 2 : 1;
    spreadSpring_ = away ? fadeSpring : lightSpring;
}

void PressMotion::advance(double seconds)
{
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
