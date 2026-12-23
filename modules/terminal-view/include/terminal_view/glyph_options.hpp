#pragma once

#include <QtTypes>

namespace terminal_view {

// How the edges of characters are smoothed.
enum class Antialiasing : quint8 {
    Grayscale,
    ClearType, // By the red, green and blue parts of a pixel, as Windows is set up.
    Aliased,
};

struct GlyphOptions {
    // Draws lines, blocks, braille and Powerline symbols to fit the cells
    // instead of taking them from the font.
    bool builtin = true;
    // Draws what the font has for several characters together, such as an
    // arrow for "->".
    bool ligatures = false;
    Antialiasing antialiasing = Antialiasing::Grayscale;

    friend bool operator==(const GlyphOptions&, const GlyphOptions&) = default;
};

} // namespace terminal_view
