#include "row_builder.hpp"

#include "contrast.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace terminal_view::detail {

using terminal_core::Cell;
using terminal_core::Rgb;
using terminal_core::Row;
using terminal_core::Underline;

namespace {

Rgb mixed(Rgb a, Rgb b)
{
    return 0xff000000u | (((a & 0xfefefe) >> 1) + ((b & 0xfefefe) >> 1));
}

// White, and nothing where others are opaque: how cell.vert tells.
constexpr Rgb coloredGlyph = 0x00ffffff;

// Lines, blocks and Powerline symbols, which meet the background of other cells.
bool meetsBackgrounds(char32_t character)
{
    return (character >= 0x2500 && character <= 0x259f) || (character >= 0xe0b0 && character <= 0xe0d7);
}

int fontStyle(const Cell& cell)
{
    return (cell.attributes & Cell::Bold ? GlyphAtlas::Bold : 0)
        | (cell.attributes & Cell::Italic ? GlyphAtlas::Italic : 0);
}

// An accent alone sits on a space.
bool isBlank(const Row& row, int column)
{
    const char32_t character = row.cells.at(column).character;
    return (character == 0 || character == ' ') && !row.clusters.contains(column);
}

} // namespace

Highlight highlight(const Row& row, int column)
{
    if (row.selectionStart >= 0 && column >= row.selectionStart && column <= row.selectionEnd)
        return Highlight::Selection;
    for (const terminal_core::Match& match : row.matches) {
        if (column >= match.first && column <= match.last)
            return match.current ? Highlight::CurrentMatch : Highlight::Match;
    }
    return Highlight::None;
}

ShownColors shownColors(const Cell& cell, Highlight highlight, const RowColors& colors)
{
    Rgb foreground = cell.foreground ? cell.foreground : colors.foreground;
    Rgb background = cell.background;
    if (cell.attributes & Cell::Inverse) {
        const Rgb shown = background ? background : colors.background;
        background = foreground;
        foreground = shown;
    }
    if (cell.attributes & Cell::Faint)
        foreground = mixed(foreground, background ? background : colors.background);
    if (highlight == Highlight::Selection) {
        background = colors.selectionBackground;
        if (colors.selectionForeground)
            foreground = colors.selectionForeground;
    } else if (highlight != Highlight::None) {
        background = highlight == Highlight::Match ? colors.matchBackground : colors.currentMatchBackground;
        foreground = colors.matchForeground;
    }
    if (colors.minimumContrast > 1 && cell.character > ' ' && !meetsBackgrounds(cell.character)) {
        // Dimmed text is to be harder to read.
        const double minimum = cell.attributes & Cell::Faint ? colors.minimumContrast / 2 : colors.minimumContrast;
        foreground = readable(foreground, background ? background : colors.background, minimum);
    }
    return {foreground, background};
}

RowBuilder::RowBuilder(GlyphAtlas& atlas, const GlyphAtlas::Face& face, const RowColors& colors)
    : atlas_(atlas)
    , face_(face)
    , colors_(colors)
    , scale_(1 / face.devicePixelRatio)
{
}

void RowBuilder::addRow(const Row& row, bool blinkOn, int cursorColumn)
{
    // Backgrounds first, since characters may reach into the next cell.
    addBackgrounds(row);
    addTexts(row, blinkOn, cursorColumn);
}

void RowBuilder::addBackgrounds(const Row& row)
{
    const CellMetrics& metrics = face_.metrics;
    const int columns = int(row.cells.size());
    RowColors colors = colors_;
    colors.minimumContrast = 1;
    Rgb runColor = 0;
    int runStart = 0;
    for (int column = 0; column <= columns; ++column) {
        const Rgb color = column < columns ? shownColors(row.cells.at(column), highlight(row, column), colors).background : 0;
        if (column == columns || color != runColor) {
            if (runColor)
                addRectangle({runStart * metrics.width, 0, (column - runStart) * metrics.width, metrics.height},
                             runColor);
            runColor = color;
            runStart = column;
        }
    }
}

void RowBuilder::addTexts(const Row& row, bool blinkOn, int cursorColumn)
{
    const int columns = int(row.cells.size());
    const int hidden = Cell::Invisible | (blinkOn ? 0 : Cell::Blink);
    const QList<quint32> ligatures = face_.options.ligatures ? findLigatures(row, cursorColumn)
                                                             : QList<quint32>(columns, GlyphAtlas::unchanged);
    for (int column = 0; column < columns; ++column) {
        const Cell& cell = row.cells.at(column);
        if (cell.columns == 0 || (cell.attributes & hidden))
            continue;
        const bool lines = cell.underline != Underline::None || cell.attributes & (Cell::StrikeOut | Cell::Overline);
        if (isBlank(row, column) && !lines)
            continue;
        const Rgb color = shownColors(cell, highlight(row, column), colors_).foreground;
        if (const quint32 ligature = ligatures.at(column); ligature == GlyphAtlas::unchanged)
            addText(row, column, color);
        else if (ligature != GlyphAtlas::absorbed)
            addGlyph(atlas_.ligature(face_, ligature, fontStyle(cell)), column, color);
        if (lines)
            addLines(cell, column, color);
    }
}

void RowBuilder::addCell(const Row& row, int column, const ShownColors& colors)
{
    const Cell& cell = row.cells.at(column);
    addRectangle({column * face_.metrics.width, 0, std::max<int>(cell.columns, 1) * face_.metrics.width,
                  face_.metrics.height},
                 colors.background);
    if (!(cell.attributes & Cell::Invisible))
        addText(row, column, colors.foreground);
}

void RowBuilder::addText(const Row& row, int column, Rgb color)
{
    const Cell& cell = row.cells.at(column);
    if (isBlank(row, column))
        return;
    const int style = fontStyle(cell);
    const auto cluster = row.clusters.constFind(column);
    addGlyph(cluster != row.clusters.cend() ? atlas_.glyph(face_, *cluster, style, cell.columns)
                                            : atlas_.glyph(face_, cell.character, style, cell.columns),
             column, color);
}

QList<quint32> RowBuilder::findLigatures(const Row& row, int cursorColumn)
{
    QList<quint32> result(row.cells.size(), GlyphAtlas::unchanged);
    const auto joins = [&](int column) {
        const Cell& cell = row.cells.at(column);
        return column != cursorColumn && cell.columns == 1 && cell.character > ' ' && cell.character < 0x10000
            && !row.clusters.contains(column);
    };
    // A ligature is drawn in one piece, so what it covers has to look alike.
    const auto alike = [&](int a, int b) {
        const Cell& left = row.cells.at(a);
        const Cell& right = row.cells.at(b);
        return left.attributes == right.attributes && highlight(row, a) == highlight(row, b)
            && shownColors(left, highlight(row, a), colors_).foreground == shownColors(right, highlight(row, b), colors_).foreground;
    };
    QString word;
    for (int column = 0; column < row.cells.size(); column += std::max<int>(1, int(word.size()))) {
        word.clear();
        for (int end = column; end < row.cells.size() && joins(end) && alike(column, end); ++end)
            word += QChar(char16_t(row.cells.at(end).character));
        if (word.size() > 1)
            std::ranges::copy(atlas_.ligatures(face_, word, fontStyle(row.cells.at(column))), result.begin() + column);
    }
    return result;
}

void RowBuilder::addGlyph(const Glyph& glyph, int column, Rgb color)
{
    if (glyph.source.isEmpty())
        return;
    const QPoint position = QPoint(column * face_.metrics.width, 0) + glyph.offset;
    addQuad({position, glyph.source.size()}, glyph.source, glyph.colored ? coloredGlyph : color);
}

void RowBuilder::addLines(const Cell& cell, int column, Rgb color)
{
    const CellMetrics& metrics = face_.metrics;
    const int left = column * metrics.width;
    const int width = cell.columns * metrics.width;
    const int line = metrics.lineWidth;
    const int y = metrics.underline;
    if (cell.attributes & Cell::StrikeOut)
        addRectangle({left, metrics.strikeOut, width, line}, color);
    if (cell.attributes & Cell::Overline)
        addRectangle({left, 0, width, line}, color);

    const Rgb underline = cell.underlineColor ? cell.underlineColor : color;
    switch (cell.underline) {
    case Underline::None:
        break;
    case Underline::Single:
        addRectangle({left, y, width, line}, underline);
        break;
    case Underline::Double:
        addRectangle({left, std::min(y, metrics.height - 3 * line), width, line}, underline);
        addRectangle({left, std::min(y + 2 * line, metrics.height - line), width, line}, underline);
        break;
    case Underline::Dotted:
        for (int x = 0; x < width; x += 2 * line)
            addRectangle({left + x, y, std::min(line, width - x), line}, underline);
        break;
    case Underline::Dashed: {
        // Two dashes a cell, so that they line up across cells.
        const int dash = std::max(1, metrics.width / 4);
        for (int x = dash / 2; x < width; x += std::max(1, metrics.width / 2))
            addRectangle({left + x, y, std::min(dash, width - x), line}, underline);
        break;
    }
    case Underline::Curly: {
        // One wave a cell, a column of pixels at a time.
        const int height = std::max(1, std::min(metrics.height - line - y, 2 * line));
        const int top = metrics.height - line - 2 * height;
        for (int x = 0; x < width; ++x) {
            const double phase = 2 * std::numbers::pi * x / metrics.width;
            addRectangle({left + x, top + qRound(height * (1 + std::sin(phase))), 1, line}, underline);
        }
        break;
    }
    }
}

void RowBuilder::addRectangle(const QRect& area, Rgb color)
{
    // The middle of the solid pixel, so that no neighbour is sampled.
    const QPoint solid = atlas_.solid();
    addQuad(area, {solid, QSize(0, 0)}, color);
    for (qsizetype i = vertices_.size() - 4; i < vertices_.size(); ++i) {
        vertices_[i].u = float(solid.x()) + 0.5f;
        vertices_[i].v = float(solid.y()) + 0.5f;
    }
}

void RowBuilder::addShape(const std::array<QPointF, 4>& corners, Rgb color)
{
    addRectangle({}, color);
    for (size_t i = 0; i < corners.size(); ++i) {
        CellVertex& vertex = vertices_[vertices_.size() - 4 + qsizetype(i)];
        vertex.x = float(corners[i].x());
        vertex.y = float(corners[i].y());
    }
}

void RowBuilder::addQuad(const QRect& area, const QRect& source, Rgb color)
{
    const float left = float(area.x() * scale_);
    const float top = float(area.y() * scale_);
    const float right = float((area.x() + area.width()) * scale_);
    const float bottom = float((area.y() + area.height()) * scale_);
    const float u1 = float(source.x());
    const float v1 = float(source.y());
    const float u2 = u1 + float(source.width());
    const float v2 = v1 + float(source.height());
    // Vertex colours are bytes in the order red, green, blue, alpha.
    const quint32 value = (color & 0xff000000) | ((color & 0xff) << 16) | (color & 0xff00) | ((color >> 16) & 0xff);
    vertices_.append({left, top, u1, v1, value});
    vertices_.append({right, top, u2, v1, value});
    vertices_.append({left, bottom, u1, v2, value});
    vertices_.append({right, bottom, u2, v2, value});
}

} // namespace terminal_view::detail
