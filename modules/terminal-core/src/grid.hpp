#pragma once

#include "handles.hpp"

#include <terminal_core/frame.hpp>

#include <QList>
#include <QString>
#include <algorithm>
#include <array>
#include <optional>

// Places in history and screen, by row from the oldest line that is kept.
namespace terminal_core::detail {

using TrackedCell = UniqueHandle<GhosttyTrackedGridRef, ghostty_tracked_grid_ref_free>;

template <typename T>
T get(GhosttyTerminal terminal, GhosttyTerminalData data)
{
    T value{};
    ghostty_terminal_get(terminal, data, &value);
    return value;
}

inline GhosttyPoint pointAt(int column, qint64 row)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_SCREEN;
    point.value.coordinate = {uint16_t(column), uint32_t(row)};
    return point;
}

// Only until the terminal changes.
inline GhosttyGridRef cellAt(GhosttyTerminal terminal, int column, qint64 row)
{
    GhosttyGridRef cell{};
    ghostty_terminal_grid_ref(terminal, pointAt(column, row), &cell);
    return cell;
}

// Adds what a cell shows, if anything was written there. Returns false for one
// that belongs to the wide character beside it.
inline bool appendCell(const GhosttyGridRef& ref, GhosttyCell cell, QString& text)
{
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    GhosttyCellContentTag content = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
    ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CONTENT_TAG, &content);
    if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
        return false;
    std::array<uint32_t, 16> characters{};
    size_t count = 1;
    if (content == GHOSTTY_CELL_CONTENT_CODEPOINT_GRAPHEME)
        ghostty_grid_ref_graphemes(&ref, characters.data(), characters.size(), &count);
    else if (content == GHOSTTY_CELL_CONTENT_CODEPOINT)
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, characters.data());
    if (characters[0] != 0)
        for (size_t i = 0; i < std::min(count, characters.size()); ++i)
            text += QChar::fromUcs4(characters[i]);
    return true;
}

// Adds the text of a row, without the blanks at its end. Also tells the column
// of each character, where there is a list for that.
void appendText(GhosttyTerminal terminal, qint64 row, int firstColumn, int endColumn, QString& text,
                QList<int>* columnsOfText = nullptr);

// Whether the line goes on in the next row.
inline bool wraps(GhosttyTerminal terminal, qint64 row)
{
    const GhosttyGridRef cell = cellAt(terminal, 0, row);
    GhosttyRow data{};
    bool wraps = false;
    ghostty_grid_ref_row(&cell, &data);
    ghostty_row_get(data, GHOSTTY_ROW_DATA_WRAP, &wraps);
    return wraps;
}

inline Rgb rgb(GhosttyColorRgb color)
{
    return 0xff000000u | (Rgb(color.r) << 16) | (Rgb(color.g) << 8) | Rgb(color.b);
}

// Keeps to a cell while lines move, until it is gone.
inline void track(TrackedCell& tracked, GhosttyTerminal terminal, const GhosttyPoint& point)
{
    if (tracked)
        ghostty_tracked_grid_ref_set(tracked.get(), terminal, point);
    else
        tracked = create<TrackedCell>([&](const GhosttyAllocator*, GhosttyTrackedGridRef* out) {
            return ghostty_terminal_grid_ref_track(terminal, point, out);
        });
}

inline std::optional<GhosttyPointCoordinate> pointOf(const TrackedCell& tracked)
{
    GhosttyPointCoordinate point{};
    if (!tracked || ghostty_tracked_grid_ref_point(tracked.get(), GHOSTTY_POINT_TAG_SCREEN, &point) != GHOSTTY_SUCCESS)
        return std::nullopt;
    return point;
}

inline qint64 historyRows(GhosttyTerminal terminal)
{
    return qint64(get<size_t>(terminal, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS));
}

inline qint64 cursorRow(GhosttyTerminal terminal)
{
    return historyRows(terminal) + get<uint16_t>(terminal, GHOSTTY_TERMINAL_DATA_CURSOR_Y);
}

// The first one that is shown.
inline qint64 shownRow(GhosttyTerminal terminal)
{
    return qint64(get<GhosttyTerminalScrollbar>(terminal, GHOSTTY_TERMINAL_DATA_SCROLLBAR).offset);
}

} // namespace terminal_core::detail
