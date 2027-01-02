#include "selection.hpp"

#include "line_reader.hpp"

#include <algorithm>
#include <vector>

namespace terminal_core::detail {
GhosttyPointCoordinate shownCellAt(const Size& size, QPointF position, int shift)
{
    const int rows = size.rows + (shift > 0 ? 1 : 0);
    const int column = std::clamp(int(position.x() / size.cellWidth), 0, size.columns - 1);
    const int row = std::clamp(int(position.y() / size.cellHeight), 0, rows - 1);
    return {uint16_t(column), uint32_t(row)};
}

Selection::Selection(GhosttyTerminal terminal)
    : terminal_(terminal)
{
    if (ghostty_selection_gesture_new(nullptr, &gesture_) != GHOSTTY_SUCCESS)
        throw std::bad_alloc();
    const auto event = [](GhosttySelectionGestureEventType type) {
        return create<EventHandle>([type](const GhosttyAllocator* allocator, GhosttySelectionGestureEvent* out) {
            return ghostty_selection_gesture_event_new(allocator, out, type);
        });
    };
    press_ = event(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS);
    drag_ = event(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG);
    release_ = event(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE);
    tick_ = event(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_AUTOSCROLL_TICK);
    setWordSeparators(defaultWordSeparators);
}

void Selection::setWordSeparators(QStringView separators)
{
    wordEnds_.assign(blanks.begin(), blanks.end());
    for (const char32_t character : separators.toUcs4()) {
        if (std::ranges::find(wordEnds_, uint32_t(character)) == wordEnds_.end())
            wordEnds_.push_back(uint32_t(character));
    }
    const GhosttyCodepoints codepoints{wordEnds_.data(), wordEnds_.size()};
    for (GhosttySelectionGestureEvent selecting : {press_.get(), drag_.get(), tick_.get()})
        ghostty_selection_gesture_event_set(selecting, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_WORD_BOUNDARY_CODEPOINTS, &codepoints);
}

Selection::~Selection()
{
    ghostty_selection_gesture_free(gesture_, terminal_);
}

void Selection::press(const Size& size, QPointF position, qint64 timeNs, qint64 repeatIntervalNs, int shift)
{
    clear();
    selecting_ = true;
    setPosition(press_.get(), size, position, shift);
    const auto time = uint64_t(timeNs);
    const auto interval = uint64_t(repeatIntervalNs);
    const double distance = size.cellWidth;
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &time);
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS,
                                        &interval);
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &distance);
    apply(press_.get());
}

void Selection::drag(const Size& size, QPointF position, bool rectangle, int shift)
{
    setPosition(drag_.get(), size, position, shift);
    const GhosttySelectionGestureGeometry geometry{uint32_t(size.columns), uint32_t(size.cellWidth), 0,
                                                   uint32_t(size.rows * size.cellHeight)};
    ghostty_selection_gesture_event_set(drag_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geometry);
    ghostty_selection_gesture_event_set(drag_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &rectangle);
    apply(drag_.get());
}

void Selection::release()
{
    selecting_ = false;
    ghostty_selection_gesture_event(gesture_, terminal_, release_.get(), nullptr);
}

int Selection::scrollDirection() const
{
    GhosttySelectionGestureAutoscroll direction = GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE;
    ghostty_selection_gesture_get(gesture_, terminal_, GHOSTTY_SELECTION_GESTURE_DATA_AUTOSCROLL, &direction);
    return direction == GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_UP ? -1
        : direction == GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_DOWN ? 1
                                                                 : 0;
}

void Selection::scroll(const Size& size, QPointF position, bool rectangle, int shift)
{
    const GhosttyPointCoordinate cell = shownCellAt(size, position); // There may be no row below then.
    const GhosttySurfacePosition surface{position.x(), position.y() - shift};
    const GhosttySelectionGestureGeometry geometry{uint32_t(size.columns), uint32_t(size.cellWidth), 0,
                                                   uint32_t(size.rows * size.cellHeight)};
    ghostty_selection_gesture_event_set(tick_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_VIEWPORT, &cell);
    ghostty_selection_gesture_event_set(tick_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &surface);
    ghostty_selection_gesture_event_set(tick_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geometry);
    ghostty_selection_gesture_event_set(tick_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &rectangle);
    apply(tick_.get());
}

void Selection::selectAll()
{
    GhosttySelection selection{};
    if (ghostty_terminal_select_all(terminal_, &selection) == GHOSTTY_SUCCESS)
        ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &selection);
}

bool Selection::selectWordAt(const Size& size, QPointF position, int shift)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    point.value.coordinate = shownCellAt(size, position, shift);
    GhosttySelection current{};
    bool inside = false;
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &current) == GHOSTTY_SUCCESS
        && ghostty_terminal_selection_contains(terminal_, &current, point, &inside) == GHOSTTY_SUCCESS && inside)
        return false;
    GhosttyGridRef cell{};
    if (ghostty_terminal_grid_ref(terminal_, point, &cell) == GHOSTTY_SUCCESS) {
        auto options = GHOSTTY_INIT_SIZED(GhosttyTerminalSelectWordOptions);
        options.ref = cell;
        options.boundary_codepoints = wordEnds_.data();
        options.boundary_codepoints_len = wordEnds_.size();
        GhosttySelection word{};
        if (ghostty_terminal_select_word(terminal_, &options, &word) == GHOSTTY_SUCCESS
            && !textOf(terminal_, word).trimmed().isEmpty()) {
            selecting_ = false;
            ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &word);
            return true;
        }
    }
    clear();
    return false;
}

bool Selection::selectOutput()
{
    for (qint64 row = cursorRow(terminal_); row >= 0; --row) {
        const GhosttyGridRef cell = cellAt(terminal_, 0, row);
        GhosttySelection selection{};
        if (ghostty_terminal_select_output(terminal_, &cell, &selection) == GHOSTTY_SUCCESS) {
            ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &selection);
            return true;
        }
    }
    return false;
}

void Selection::clear()
{
    selecting_ = false;
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, nullptr);
}

bool Selection::exists() const
{
    GhosttySelection selection{};
    return ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selection) == GHOSTTY_SUCCESS;
}

QString Selection::text() const
{
    GhosttySelection selection{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selection) != GHOSTTY_SUCCESS)
        return {};
    return textOf(terminal_, selection);
}

QString Selection::html(const QString& style, bool boldIsBright, const ShownColorsOf& shown) const
{
    GhosttySelection selection{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selection) != GHOSTTY_SUCCESS)
        return {};
    return htmlOf(terminal_, selection, style, boldIsBright, shown);
}

void Selection::setPosition(GhosttySelectionGestureEvent event, const Size& size, QPointF position, int shift)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    point.value.coordinate = shownCellAt(size, position, shift);
    GhosttyGridRef cell{};
    ghostty_terminal_grid_ref(terminal_, point, &cell);
    const GhosttySurfacePosition surface{position.x(), position.y() - shift};
    ghostty_selection_gesture_event_set(event, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &cell);
    ghostty_selection_gesture_event_set(event, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &surface);
}

void Selection::apply(GhosttySelectionGestureEvent event)
{
    GhosttySelection selection{};
    if (ghostty_selection_gesture_event(gesture_, terminal_, event, &selection) == GHOSTTY_SUCCESS)
        ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &selection);
}

} // namespace terminal_core::detail
