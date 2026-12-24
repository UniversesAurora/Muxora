// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <array>

namespace glass_ui {

// Three rows of a color transformation: factors of red, green and blue, and
// what is added. Works on straight, gamma-encoded colors, as macOS does.
using ColorMatrix = std::array<std::array<float, 4>, 3>;

// Maps luminance from 0..1 to black..white, scales the color difference by
// `saturation` and then covers the result with `fill`.
ColorMatrix toneMatrix(double white, double black, double saturation, const QColor& fill = Qt::transparent);

// Scales luminance and color difference and adds `bias`: what edge lights do
// to the glass below them.
ColorMatrix vibrancyMatrix(double luminance, double chroma, double bias);

// What a tinted glass does to what shows through: the tint, keeping some of
// the light and dark below.
ColorMatrix tintMatrix(const QColor& tint, bool dark);

} // namespace glass_ui
