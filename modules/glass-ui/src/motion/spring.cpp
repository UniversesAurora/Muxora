// SPDX-License-Identifier: MIT
#include "spring.hpp"

#include <cmath>
#include <numbers>

namespace glass_ui {

void SpringState::advance(const Spring& spring, double seconds)
{
    // x'' + 2 decay x' + frequency^2 x = 0 for the distance x to the target.
    const double frequency = 2 * std::numbers::pi / spring.response;
    const double decay = spring.damping * frequency;
    const double distance = value - target;
    const double drive = velocity + decay * distance;
    const double fade = std::exp(-decay * seconds);
    const double difference = frequency * frequency - decay * decay;
    // cos and sin(w t) / w, or their hyperbolic forms when overdamped.
    double cosine = 1;
    double sine = seconds;
    if (difference > 1e-9) {
        const double swing = std::sqrt(difference);
        cosine = std::cos(swing * seconds);
        sine = std::sin(swing * seconds) / swing;
    } else if (difference < -1e-9) {
        const double swing = std::sqrt(-difference);
        cosine = std::cosh(swing * seconds);
        sine = std::sinh(swing * seconds) / swing;
    }
    const double position = fade * (distance * cosine + drive * sine);
    velocity = fade * (drive * cosine - distance * difference * sine) - decay * position;
    value = target + position;
}

void SpringState::aim(double newTarget, const Spring& spring, double impulse)
{
    const double frequency = 2 * std::numbers::pi / spring.response;
    velocity += impulse * frequency * frequency * (newTarget - target);
    target = newTarget;
}

bool SpringState::settled(const Spring& spring, double tolerance) const
{
    // The largest distance still possible with the energy that is left.
    const double frequency = 2 * std::numbers::pi / spring.response;
    return std::hypot(value - target, velocity / frequency) <= tolerance;
}

void SpringState::finish()
{
    value = target;
    velocity = 0;
}

} // namespace glass_ui
