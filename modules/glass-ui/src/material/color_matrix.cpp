// SPDX-License-Identifier: MIT
//
// Follows yccComposite of IPR and resolveAdaptiveColor of UiUi,
// Copyright (c) 2025-2026 ktiays, MIT license (third_party/licenses/uiui.txt).
#include "color_matrix.hpp"

#include <algorithm>

namespace glass_ui {
namespace {

constexpr std::array luma{0.2126, 0.7152, 0.0722}; // Rec. 709

} // namespace

ColorMatrix toneMatrix(double white, double black, double saturation, const QColor& fill)
{
    // Luminance l becomes black + (white - black) l, every channel's distance
    // from it is multiplied by the saturation.
    const double keep = 1 - fill.alphaF();
    const std::array fills{fill.redF(), fill.greenF(), fill.blueF()};
    ColorMatrix result;
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column)
            result[row][column] = float(keep * ((white - black - saturation) * luma[column] + (row == column ? saturation : 0)));
        result[row][3] = float(keep * black + fills[row] * fill.alphaF());
    }
    return result;
}

ColorMatrix vibrancyMatrix(double luminance, double chroma, double bias)
{
    ColorMatrix result;
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column)
            result[row][column] = float((luminance - chroma) * luma[column] + (row == column ? chroma : 0));
        result[row][3] = float(bias);
    }
    return result;
}

ColorMatrix tintMatrix(const QColor& tint, bool dark)
{
    constexpr float leastDivisor = 1.0f / 256;
    const std::array channels{tint.redF(), tint.greenF(), tint.blueF()};
    const float highest = std::ranges::max(channels);
    const float lowest = std::ranges::min(channels);
    ColorMatrix result{};
    if (highest == lowest) {
        // A gray: over the glass at three quarters, then stretched to the
        // range between a lighter and a darker shade of itself.
        const float white = std::max(highest + (1 - highest) * 0.8f, leastDivisor);
        const float black = std::min(highest * 0.2f, 1 - leastDivisor);
        const float gain = 0.25f / white / (1 - black);
        const float bias = (0.75f * highest / white + 1 - 1 / white) / (1 - black);
        for (size_t row = 0; row < 3; ++row) {
            result[row][row] = gain;
            result[row][3] = bias;
        }
        return result;
    }
    // A color: the glass below only moves along the tint, not to other hues.
    const float saturation = (highest - lowest) / highest;
    const float gray = 1 - saturation;
    std::array<float, 3> direction;
    float square = 0;
    float sum = 0;
    for (size_t column = 0; column < 3; ++column) {
        direction[column] = dark ? channels[column] : 1 - channels[column];
        square += direction[column] * direction[column];
        sum += direction[column];
    }
    for (size_t row = 0; row < 3; ++row) {
        const float grayBias = channels[row] - (dark ? 0.0f : 0.5f);
        const float projection = (dark ? 0.5f : 0.3f * (0.5f + 0.5f * channels[row])) / square;
        for (size_t column = 0; column < 3; ++column)
            result[row][column] = saturation * projection * direction[column];
        result[row][row] += gray * 0.5f;
        const float colorBias = dark ? channels[row] : channels[row] - sum * projection;
        result[row][3] = saturation * colorBias + gray * grayBias;
    }
    return result;
}

} // namespace glass_ui
