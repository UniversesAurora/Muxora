#pragma once

#include "glyph_atlas.hpp"

class QPainter;

namespace terminal_view::detail {

// Characters that continue in the next cell: lines and boxes, blocks, braille
// and the separators of prompts. Those of a font leave gaps when its cells are
// not exactly as large as ours.
[[nodiscard]] bool drawsBoxGlyph(char32_t character);
// Fills a cell of these metrics at the painter's origin, in white.
void drawBoxGlyph(QPainter& painter, char32_t character, const CellMetrics& metrics);

} // namespace terminal_view::detail
