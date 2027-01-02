#pragma once

#include <QFont>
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
    QFont::Weight boldWeight = QFont::Bold; // What is not bold has that of the font.
    // Cells are as many times as high as the font wants it, and wider by so
    // many item units. The font's ligatures do not fit wider ones.
    qreal lineHeight = 1;
    qreal letterSpacing = 0;

    friend bool operator==(const GlyphOptions&, const GlyphOptions&) = default;
};

} // namespace terminal_view
