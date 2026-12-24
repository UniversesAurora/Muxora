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
    // A color: only the luminance of the glass below counts. It moves between
    // the tint itself and another shade of it, which is given in HSL.
    const auto range = [](float lightness) { return 1 - std::abs(2 * lightness - 1); };
    const float lightness = (highest + lowest) / 2;
    const float shadeLightness = std::min(lightness * (dark ? 1.1f : 0.6f), 1.0f);
    const float chroma = (dark ? 0.95f : 1.2f) * range(shadeLightness) / range(lightness);
    const float tintLuma = dark ? 0.15f : 1.0f;
    const float shadeLuma = dark ? 0.75f : 0.15f;
    for (size_t row = 0; row < 3; ++row) {
        const float shade = std::clamp(shadeLightness + chroma * (channels[row] - lightness), 0.0f, 1.0f);
        const float gain = (shade - channels[row]) / (shadeLuma - tintLuma);
        for (size_t column = 0; column < 3; ++column)
            result[row][column] = gain * float(luma[column]);
        result[row][3] = channels[row] - gain * tintLuma;
    }
    return result;
}

} // namespace glass_ui
