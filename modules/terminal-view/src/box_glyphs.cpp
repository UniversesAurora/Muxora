#include "box_glyphs.hpp"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <array>

namespace terminal_view::detail {
namespace {

enum Weight { None, Light, Heavy, Double };

// The lines of U+2500 to U+257F from the middle of the cell: two bits each for
// up, right, down and left, as their names in Unicode say. Zero for the dashed
// lines, arcs and diagonals, which are drawn apart.
constexpr std::array<quint8, 128> boxLines{
    0x11, 0x22, 0x44, 0x88, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, 0x24, 0x18, 0x28,
    0x05, 0x06, 0x09, 0x0a, 0x50, 0x60, 0x90, 0xa0, 0x41, 0x42, 0x81, 0x82, 0x54, 0x64, 0x94, 0x58,
    0x98, 0xa4, 0x68, 0xa8, 0x45, 0x46, 0x85, 0x49, 0x89, 0x86, 0x4a, 0x8a, 0x15, 0x16, 0x25, 0x26,
    0x19, 0x1a, 0x29, 0x2a, 0x51, 0x52, 0x61, 0x62, 0x91, 0x92, 0xa1, 0xa2, 0x55, 0x56, 0x65, 0x66,
    0x95, 0x59, 0x99, 0x96, 0xa5, 0x5a, 0x69, 0xa6, 0x6a, 0x9a, 0xa9, 0xaa, 0x00, 0x00, 0x00, 0x00,
    0x33, 0xcc, 0x34, 0x1c, 0x3c, 0x07, 0x0d, 0x0f, 0x70, 0xd0, 0xf0, 0x43, 0xc1, 0xc3, 0x74, 0xdc,
    0xfc, 0x47, 0xcd, 0xcf, 0x37, 0x1d, 0x3f, 0x73, 0xd1, 0xf3, 0x77, 0xdd, 0xff, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x10, 0x04, 0x02, 0x80, 0x20, 0x08, 0x21, 0x48, 0x12, 0x84,
};

// Where strokes lie across one direction of the cell.
struct Bands {
    struct Band {
        int from;
        int to;
    };
    Band light;
    Band heavy;
    Band both; // Two light strokes with the place of one between them.

    Bands(int size, int line)
        : light{(size - line) / 2, (size - line) / 2 + line}
        , heavy{(size - 2 * line) / 2, (size - 2 * line) / 2 + 2 * line}
        , both{light.from - line, light.to + line}
    {
    }
};

class CellPainter {
public:
    CellPainter(QPainter& painter, const CellMetrics& metrics)
        : painter_(painter)
        , width_(metrics.width)
        , height_(metrics.height)
        , line_(metrics.lineWidth)
        , columns_(metrics.width, metrics.lineWidth)
        , rows_(metrics.height, metrics.lineWidth)
    {
    }

    void lines(quint8 weights)
    {
        const auto up = Weight(weights >> 6);
        const auto right = Weight(weights >> 4 & 3);
        const auto down = Weight(weights >> 2 & 3);
        const auto left = Weight(weights & 3);
        arm(true, true, up, down, left, right);
        arm(true, false, down, up, left, right);
        arm(false, true, left, right, up, down);
        arm(false, false, right, left, up, down);
    }

    void dashes(int count, bool vertical, bool heavy)
    {
        const int length = vertical ? height_ : width_;
        const int gap = std::max(1, length / (3 * count));
        const Bands& across = vertical ? columns_ : rows_;
        for (int i = 0; i < count; ++i)
            fill(vertical, length * i / count + gap / 2, length * (i + 1) / count - (gap - gap / 2),
                 heavy ? across.heavy : across.light);
    }

    // From the middle of one side to the middle of another; -1 is left and up.
    void arc(int x, int y)
    {
        const QPointF middle = this->middle();
        const qreal radius = std::min(width_, height_) / 2.0;
        constexpr qreal control = 0.4477; // Makes the curve a part of a circle.
        QPainterPath path({middle.x(), y > 0 ? qreal(height_) : 0});
        path.lineTo(middle.x(), middle.y() + y * radius);
        path.cubicTo(middle.x(), middle.y() + y * radius * control, middle.x() + x * radius * control, middle.y(),
                     middle.x() + x * radius, middle.y());
        path.lineTo(x > 0 ? width_ : 0, middle.y());
        stroke(path);
    }

    void diagonal(bool rising)
    {
        // Longer than the cell, so that it reaches the corners in full width.
        QPainterPath path(QPointF(-width_, rising ? 2 * height_ : -height_));
        path.lineTo(2 * width_, rising ? -height_ : 2 * height_);
        stroke(path);
    }

    void block(int code)
    {
        const auto eighths = [](int size, int count) { return (size * count + 4) / 8; };
        if (code == 0x80) {
            rectangle(0, 0, width_, eighths(height_, 4));
        } else if (code <= 0x88) {
            rectangle(0, eighths(height_, 0x88 - code), width_, height_); // Where the upper part ends.
        } else if (code <= 0x8f) {
            rectangle(0, 0, eighths(width_, 0x90 - code), height_);
        } else if (code == 0x90) {
            rectangle(eighths(width_, 4), 0, width_, height_);
        } else if (code <= 0x93) {
            painter_.fillRect(0, 0, width_, height_, QColor(255, 255, 255, 64 * (code - 0x90)));
        } else if (code == 0x94) {
            rectangle(0, 0, width_, eighths(height_, 1));
        } else if (code == 0x95) {
            rectangle(eighths(width_, 7), 0, width_, height_);
        } else {
            // Upper left, upper right, lower left and lower right.
            constexpr std::array<quint8, 10> quarters{0b0010, 0b0001, 0b1000, 0b1011, 0b1001,
                                                      0b1110, 0b1101, 0b0100, 0b0110, 0b0111};
            const int parts = quarters[size_t(code - 0x96)];
            const int x = eighths(width_, 4);
            const int y = eighths(height_, 4);
            if (parts & 0b1000)
                rectangle(0, 0, x, y);
            if (parts & 0b0100)
                rectangle(x, 0, width_, y);
            if (parts & 0b0010)
                rectangle(0, y, x, height_);
            if (parts & 0b0001)
                rectangle(x, y, width_, height_);
        }
    }

    void braille(int dots)
    {
        const int size = std::max(1, std::min(width_ / 4, height_ / 8));
        for (int i = 0; i < 8; ++i) {
            if (!(dots >> i & 1))
                continue;
            // The lowest two were added to the first six, which go down.
            const int column = i < 6 ? i / 3 : i - 6;
            const int row = i < 6 ? i % 3 : 3;
            const int x = width_ * (2 * column + 1) / 4 - size / 2;
            const int y = height_ * (2 * row + 1) / 8 - size / 2;
            rectangle(x, y, x + size, y + size);
        }
    }

    // U+E0B0 to U+E0BF: solid and thin ones take turns.
    void powerline(int index)
    {
        const qreal w = width_;
        const qreal h = height_;
        const bool thin = index & 1;
        QPainterPath path;
        switch (index / 2) {
        case 0: path.addPolygon(QPolygonF({{0, 0}, {w, h / 2}, {0, h}})); break;
        case 1: path.addPolygon(QPolygonF({{w, 0}, {0, h / 2}, {w, h}})); break;
        case 2:
            path.moveTo(0, 0);
            path.arcTo(QRectF(-w, 0, 2 * w, h), 90, -180);
            break;
        case 3:
            path.moveTo(w, 0);
            path.arcTo(QRectF(0, 0, 2 * w, h), 90, 180);
            break;
        case 4:
        case 7:
            if (thin)
                return diagonal(false);
            path.addPolygon(index / 2 == 4 ? QPolygonF({{0, 0}, {w, h}, {0, h}}) : QPolygonF({{0, 0}, {w, 0}, {w, h}}));
            break;
        default:
            if (thin)
                return diagonal(true);
            path.addPolygon(index / 2 == 5 ? QPolygonF({{w, 0}, {w, h}, {0, h}}) : QPolygonF({{0, 0}, {w, 0}, {0, h}}));
            break;
        }
        if (thin)
            return stroke(path);
        painter_.setRenderHint(QPainter::Antialiasing);
        painter_.fillPath(path, Qt::white);
    }

private:
    [[nodiscard]] QPointF middle() const { return {columns_.light.from + line_ / 2.0, rows_.light.from + line_ / 2.0}; }

    void rectangle(int left, int top, int right, int bottom)
    {
        painter_.fillRect(left, top, right - left, bottom - top, Qt::white);
    }

    void fill(bool vertical, int from, int to, const Bands::Band& across)
    {
        if (vertical)
            rectangle(across.from, from, across.to, to);
        else
            rectangle(from, across.from, to, across.to);
    }

    void stroke(const QPainterPath& path)
    {
        painter_.setRenderHint(QPainter::Antialiasing);
        painter_.strokePath(path, QPen(Qt::white, line_, Qt::SolidLine, Qt::FlatCap));
    }

    // A line from the edge at the start (left or top) or the end to the middle,
    // and as far on as it takes to meet the two lines across it without a gap
    // or a bump.
    void arm(bool vertical, bool start, Weight weight, Weight opposite, Weight before, Weight after)
    {
        if (weight == None)
            return;
        const Bands& along = vertical ? rows_ : columns_;
        const Bands& across = vertical ? columns_ : rows_;
        const int edge = start ? 0 : vertical ? height_ : width_;
        const auto farSide = [start](const Bands::Band& band) { return start ? band.to : band.from; };
        const int nearSide = start ? along.light.from : along.light.to;

        int reach = farSide(along.light);
        if (before == Heavy || after == Heavy)
            reach = farSide(along.heavy);
        else if (before == after && before != None && opposite != weight)
            reach = nearSide; // It ends at a line that passes by.
        else if (before == Double || after == Double)
            reach = farSide(along.both);
        const auto draw = [&](int end, const Bands::Band& band) {
            fill(vertical, std::min(edge, end), std::max(edge, end), band);
        };
        if (weight == Light) {
            draw(reach, across.light);
        } else if (weight == Heavy) {
            draw(reach, across.heavy);
        } else {
            // Each of the two turns into its neighbour of another double line.
            draw(before == Double ? nearSide : reach, {across.both.from, across.light.from});
            draw(after == Double ? nearSide : reach, {across.light.to, across.both.to});
        }
    }

    QPainter& painter_;
    int width_;
    int height_;
    int line_;
    Bands columns_;
    Bands rows_;
};

} // namespace

bool drawsBoxGlyph(char32_t character)
{
    return (character >= 0x2500 && character <= 0x259f) || (character >= 0x2800 && character <= 0x28ff)
        || (character >= 0xe0b0 && character <= 0xe0bf);
}

void drawBoxGlyph(QPainter& painter, char32_t character, const CellMetrics& metrics)
{
    CellPainter cell(painter, metrics);
    const int code = int(character & 0xff);
    if (character >= 0xe0b0)
        cell.powerline(code - 0xb0);
    else if (character >= 0x2800)
        cell.braille(code);
    else if (code >= 0x80)
        cell.block(code);
    else if (code >= 0x04 && code <= 0x0b)
        cell.dashes(code < 0x08 ? 3 : 4, code & 2, code & 1);
    else if (code >= 0x4c && code <= 0x4f)
        cell.dashes(2, code & 2, code & 1);
    else if (code >= 0x6d && code <= 0x70)
        cell.arc(code == 0x6d || code == 0x70 ? 1 : -1, code <= 0x6e ? 1 : -1);
    else if (code == 0x71 || code == 0x72)
        cell.diagonal(code == 0x71);
    else if (code == 0x73) {
        cell.diagonal(true);
        cell.diagonal(false);
    } else
        cell.lines(boxLines[size_t(code)]);
}

} // namespace terminal_view::detail
