#pragma once

#include "cell_material.hpp"

#include <terminal_core/frame.hpp>

#include <QColor>
#include <QList>
#include <array>

namespace terminal_view::detail {

// Colours that a row does not say itself.
struct RowColors {
    terminal_core::Rgb foreground = 0;
    terminal_core::Rgb background = 0;
    terminal_core::Rgb selectionBackground = 0;
    terminal_core::Rgb selectionForeground = 0; // Zero keeps the text's own.
    // Of what was searched for, and of the match that was gone to.
    terminal_core::Rgb matchBackground = 0;
    terminal_core::Rgb currentMatchBackground = 0;
    terminal_core::Rgb matchForeground = 0;
    double minimumContrast = 1; // Text has that much; 1 leaves it as it is.

    friend bool operator==(const RowColors&, const RowColors&) = default;
};

// Colours of a cell as shown, after reversal, dimming, highlighting and what
// makes text readable. A zero background needs no drawing.
struct ShownColors {
    terminal_core::Rgb foreground = 0;
    terminal_core::Rgb background = 0;
};
enum class Highlight : quint8 { None, Match, CurrentMatch, Selection };
[[nodiscard]] Highlight highlight(const terminal_core::Row& row, int column);
[[nodiscard]] ShownColors shownColors(const terminal_core::Cell& cell, Highlight highlight, const RowColors& colors);

// Turns rows into rectangles, four vertices each. Positions are in device
// pixels from the row's top left corner; scale brings them to item units.
class RowBuilder {
public:
    RowBuilder(GlyphAtlas& atlas, const GlyphAtlas::Face& face, const RowColors& colors);

    // Text that blinks is left out while it is off. No ligature covers the
    // column of the cursor, so that one sees what it is on.
    void addRow(const terminal_core::Row& row, bool blinkOn = true, int cursorColumn = -1);
    // The two halves of it, for what goes between them.
    void addBackgrounds(const terminal_core::Row& row);
    void addTexts(const terminal_core::Row& row, bool blinkOn, int cursorColumn);
    // One cell over the row, in the given colours: a block cursor.
    void addCell(const terminal_core::Row& row, int column, const ShownColors& colors);
    void addRectangle(const QRect& area, terminal_core::Rgb color);
    // Top left, top right, bottom left, bottom right, in item units.
    void addShape(const std::array<QPointF, 4>& corners, terminal_core::Rgb color);

    [[nodiscard]] const QList<CellVertex>& vertices() const { return vertices_; }

private:
    void addText(const terminal_core::Row& row, int column, terminal_core::Rgb color);
    // For each cell, as from GlyphAtlas::ligatures.
    [[nodiscard]] QList<quint32> findLigatures(const terminal_core::Row& row, int cursorColumn);
    void addGlyph(const Glyph& glyph, int column, terminal_core::Rgb color);
    void addLines(const terminal_core::Cell& cell, int column, terminal_core::Rgb color);
    void addQuad(const QRect& area, const QRect& source, terminal_core::Rgb color);

    GlyphAtlas& atlas_;
    const GlyphAtlas::Face& face_;
    const RowColors& colors_;
    qreal scale_;
    QList<CellVertex> vertices_;
};

} // namespace terminal_view::detail
