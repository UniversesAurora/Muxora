// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>

namespace glass_ui {

// How circular a corner is along a side too short for the full curve, see
// edgeDistance() in shape.glsl.
inline float circular(double side, double radius)
{
    constexpr double expansion = 1.516390;
    return float(std::clamp((expansion - side / (2 * radius)) / (expansion - 1), 0.0, 1.0));
}

} // namespace glass_ui
