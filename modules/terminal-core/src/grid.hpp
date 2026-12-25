#pragma once

#include "handles.hpp"

#include <QtTypes>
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
