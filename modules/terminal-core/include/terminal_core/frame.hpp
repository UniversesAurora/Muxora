#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QRect>
#include <QString>
#include <memory>

namespace terminal_core {

// 0xAARRGGBB, the layout of QRgb. Zero stands for "not set", so that a view
// can tell the default background from the same colour set by the program.
using Rgb = quint32;

enum class Underline : quint8 { None, Single, Double, Curly, Dotted, Dashed };

struct Cell {
    enum Attribute : quint8 {
        Bold = 0x01,
        Italic = 0x02,
        Faint = 0x04,
        Blink = 0x08,
        Inverse = 0x10,
        Invisible = 0x20,
        StrikeOut = 0x40,
        Overline = 0x80,
    };

    char32_t character = 0; // Zero when the cell shows no text.
    Rgb foreground = 0;
    Rgb background = 0;
    Rgb underlineColor = 0;
    quint8 attributes = 0;
    Underline underline = Underline::None;
    // Columns the character covers. Zero for the second half of a wide one.
    quint8 columns = 1;
    bool hyperlink = false;

    friend bool operator==(const Cell&, const Cell&) = default;
};

// Columns that hold what was searched for, both inclusive.
struct Match {
    int first = 0;
    int last = 0;
    bool current = false; // The one that was gone to.

    friend bool operator==(const Match&, const Match&) = default;
};

struct Row {
    QList<Cell> cells;
    // Text of the cells that hold more than one code point, by column.
    QHash<int, QString> clusters;
    // Selected columns, both inclusive; -1 when nothing is selected.
    int selectionStart = -1;
    int selectionEnd = -1;
    QList<Match> matches;
    bool wraps = false;  // The line goes on in the next row.
    bool blinks = false; // Some of its cells do.
    bool links = false;  // Some of its cells are part of one.

    friend bool operator==(const Row&, const Row&) = default;
};

enum class CursorShape : quint8 { Block, HollowBlock, Bar, Underline };

struct Cursor {
    int column = 0;
    int row = 0;
    CursorShape shape = CursorShape::Block;
    bool visible = false; // False as well when scrolled out of the frame.
    bool blinking = false;
    bool wide = false;    // Covers both columns of a wide character.

    friend bool operator==(const Cursor&, const Cursor&) = default;
};

// Red, green, blue and, when it has any, alpha, not premultiplied: a byte each,
// and nothing between the rows.
struct Image {
    QSize size;
    bool alpha = true;
    QByteArray pixels;
};

// In the order they are drawn, from the bottom up.
enum class ImageLayer : quint8 { BelowBackground, BelowText, AboveText };

// A picture that a program has put on the screen.
struct PlacedImage {
    // The same object as long as its pixels stay the same.
    std::shared_ptr<const Image> image;
    ImageLayer layer = ImageLayer::AboveText;
    QRect source;  // The part of the image that shows.
    // Where to, in pixels of the terminal from its first cell. It may reach
    // beyond the frame. Not whole numbers, as programs may ask for any size.
    QRectF target;
};

// What the terminal shows at one moment. A value: it shares nothing with the
// terminal, so another thread may keep and draw it. Rows that did not change
// since the previous frame are the same objects, also after scrolling, so a
// view can tell by pointer which rows it has to rebuild.
struct Frame {
    int columns = 0;
    QList<std::shared_ptr<const Row>> rows;
    // Just out of sight, for a view that stands between two rows. None at the end.
    std::shared_ptr<const Row> rowBelow;

    // Of all rows, with the one below.
    [[nodiscard]] qsizetype rowCount() const { return rows.size() + (rowBelow ? 1 : 0); }
    [[nodiscard]] const std::shared_ptr<const Row>& row(qsizetype index) const { return index < rows.size() ? rows.at(index) : rowBelow; }
    [[nodiscard]] std::shared_ptr<const Row>& row(qsizetype index) { return index < rows.size() ? rows[index] : rowBelow; }
    Cursor cursor;
    Rgb foreground = 0;
    Rgb background = 0;
    Rgb cursorColor = 0; // Zero when the program did not choose one.
    QList<PlacedImage> images; // In the order they are drawn.
    int nextImageMs = -1;      // Until an animated one moves on; -1 when none does.
    // Rows of history and screen together, and the first one shown.
    qint64 totalRows = 0;
    qint64 firstRow = 0;
};

} // namespace terminal_core
