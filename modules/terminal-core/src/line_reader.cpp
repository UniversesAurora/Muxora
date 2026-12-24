#include "line_reader.hpp"

#include <algorithm>
#include <utility>

namespace terminal_core::detail {
namespace {

GhosttyPoint pointAt(int column, qint64 row)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_SCREEN;
    point.value.coordinate = {uint16_t(column), uint32_t(row)};
    return point;
}

template<typename Text>
Text formatted(GhosttyTerminal terminal, const GhosttySelection& selection, GhosttyFormatterFormat format, Text (*made)(QByteArrayView))
{
    using FormatterHandle = UniqueHandle<GhosttyFormatter, ghostty_formatter_free>;
    const auto formatter = create<FormatterHandle>([terminal](const GhosttyAllocator* allocator, GhosttyFormatter* out) {
        return ghostty_formatter_terminal_new(allocator, out, terminal);
    });
    const bool yes = true;
    const GhosttyFormatterExtras none = GHOSTTY_FORMATTER_EXTRAS_NONE;
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_EMIT, &format);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_EXTRAS, &none);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_TRIM, &yes);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
    uint8_t* bytes = nullptr;
    size_t length = 0;
    if (ghostty_formatter_format_alloc(formatter.get(), nullptr, &bytes, &length) != GHOSTTY_SUCCESS)
        return {};
    const Text text = made({bytes, qsizetype(length)});
    ghostty_free(nullptr, bytes, length);
    return text;
}

} // namespace

QString textOf(GhosttyTerminal terminal, const GhosttySelection& selection)
{
    return formatted<QString>(terminal, selection, GHOSTTY_FORMATTER_FORMAT_PLAIN, [](QByteArrayView text) { return QString::fromUtf8(text); });
}

QByteArray styledTextOf(GhosttyTerminal terminal, const GhosttySelection& selection)
{
    return formatted<QByteArray>(terminal, selection, GHOSTTY_FORMATTER_FORMAT_VT, [](QByteArrayView text) { return text.toByteArray(); });
}

LineReader::LineReader(GhosttyTerminal terminal)
    : terminal_(terminal)
{
    const GhosttyPoint point = pointAt(0, cursorRow());
    next_ = create<decltype(next_)>([&](const GhosttyAllocator*, GhosttyTrackedGridRef* out) {
        return ghostty_terminal_grid_ref_track(terminal, point, out);
    });
}

qsizetype LineReader::untilRead(QByteArrayView bytes)
{
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        const char byte = bytes.at(i);
        const Sequence before = std::exchange(sequence_, Sequence::None);
        if (byte == '\x1b') {
            sequence_ = Sequence::Escape;
        } else if (before == Sequence::Escape && byte == '[') {
            sequence_ = Sequence::Control;
            parameter_ = '0';
        } else if (before == Sequence::Escape && byte == 'c') {
            erased_ = Erased::Everything;
            return i + 1;
        } else if (before == Sequence::Control && byte >= '0' && byte <= '9') {
            sequence_ = Sequence::Control;
            parameter_ = byte;
        } else if (before == Sequence::Control && byte == 'J' && (parameter_ == '0' || parameter_ == '2')) {
            erased_ = parameter_ == '0' ? Erased::Below : Erased::Screen;
            return i + 1;
        } else if (byte == '\n') {
            return i + 1;
        }
    }
    return bytes.size();
}

void LineReader::read(const std::function<void(const QString&)>& finished)
{
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE)
        return;
    const qint64 cursor = cursorRow();
    qint64 row = next();
    // Other lines will come where the erased ones were.
    const Erased erased = std::exchange(erased_, Erased::Nothing);
    if (erased == Erased::Everything) {
        row = cursor;
    } else if (erased == Erased::Screen) {
        size_t history = 0;
        ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, &history);
        row = std::min(row, qint64(history));
    } else if (erased == Erased::Below) {
        uint16_t column = 0;
        ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X, &column);
        row = std::min(row, cursor + (column > 0));
    }
    // Not at once: the cursor often only moves to the first of them now.
    while (erased == Erased::Nothing && row < cursor) {
        qint64 last = row;
        while (last < cursor && wraps(last))
            ++last;
        if (last == cursor)
            break;
        finished(text(row, last));
        row = last + 1;
    }
    setNext(row);
}

QString LineReader::unfinished() const
{
    return text(next(), std::max(next(), cursorRow()));
}

qint64 LineReader::cursorRow() const
{
    size_t history = 0;
    uint16_t row = 0;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, &history);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &row);
    return qint64(history) + row;
}

// The cursor's when that line is gone.
qint64 LineReader::next() const
{
    GhosttyPointCoordinate point{};
    return ghostty_tracked_grid_ref_point(next_.get(), GHOSTTY_POINT_TAG_SCREEN, &point) == GHOSTTY_SUCCESS ? qint64(point.y)
                                                                                                             : cursorRow();
}

void LineReader::setNext(qint64 row)
{
    ghostty_tracked_grid_ref_set(next_.get(), terminal_, pointAt(0, row));
}

bool LineReader::wraps(qint64 row) const
{
    GhosttyGridRef cell{};
    GhosttyRow data{};
    bool wrap = false;
    ghostty_terminal_grid_ref(terminal_, pointAt(0, row), &cell);
    ghostty_grid_ref_row(&cell, &data);
    ghostty_row_get(data, GHOSTTY_ROW_DATA_WRAP, &wrap);
    return wrap;
}

QString LineReader::text(qint64 firstRow, qint64 lastRow) const
{
    uint16_t columns = 0;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    GhosttySelection lines{};
    ghostty_terminal_grid_ref(terminal_, pointAt(0, firstRow), &lines.start);
    ghostty_terminal_grid_ref(terminal_, pointAt(columns - 1, lastRow), &lines.end);
    return textOf(terminal_, lines);
}

} // namespace terminal_core::detail
