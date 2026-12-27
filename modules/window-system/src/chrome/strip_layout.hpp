// SPDX-License-Identifier: MIT
#pragma once

#include <QVector>
#include <span>

namespace window_system {

// Between the strips of a row, between the rows and to the window's edges, and
// the height of a strip with one line; before the scale of the interface.
inline constexpr int stripGap = 8;
inline constexpr int stripLineHeight = 28;
// The least width that can be saved.
inline constexpr int leastStripWidth = 8;

// What a strip asks for, in pixels.
struct StripSize {
    enum class Stretch {
        None,
        First, // Takes what is left up to its maximum, before all others.
        All,   // Takes what is left then, so that blanks get none.
    };
    int minimum = 0;
    int natural = 0;
    int maximum = 0; // With Stretch::First.
    Stretch stretch = Stretch::None;
    // The only widths it can have, from the least, as where it is wide enough
    // for one button more. Empty where any will do.
    QVector<int> steps;
    // Where a row is too narrow, those with steps give way from the least.
    int keep = 0;
    bool blank = false;
    bool operator==(const StripSize&) const = default;
};

struct StripWish {
    StripSize size;
    int width = -1; // That the user gave it, or -1.
};

struct StripPlace {
    int x = 0;
    int width = 0;
    bool operator==(const StripPlace&) const = default;
};

// The places of the strips of a row between `begin` and `end`, of a window as
// wide as `window`: two blanks that take what is left keep what is between them
// in its middle, as far as there is room.
[[nodiscard]] QVector<StripPlace> layoutStripRow(std::span<const StripWish> strips, int begin, int end, int window, int gap);

// The room that they need at least.
[[nodiscard]] int minimumRowWidth(std::span<const StripWish> strips, int gap);

} // namespace window_system
