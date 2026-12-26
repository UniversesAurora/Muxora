// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>

namespace glass_ui {

// Unchanged between the limits; past them ever less, up to a third of their
// distance.
inline double softLimit(double value, double low, double high)
{
    if (value >= low && value <= high)
        return value;
    const double reach = (high - low) / 3;
    const double edge = value > high ? high : low;
    return edge + reach * std::tanh(0.55 * (value - edge) / reach);
}

} // namespace glass_ui
