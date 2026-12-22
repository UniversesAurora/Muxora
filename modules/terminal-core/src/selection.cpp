#include "selection.hpp"

#include <algorithm>

namespace terminal_core::detail {
namespace {

GhosttyPointCoordinate cellAt(const Size& size, QPointF position)
{
    const int column = std::clamp(int(position.x() / size.cellWidth), 0, size.columns - 1);
    const int row = std::clamp(int(position.y() / size.cellHeight), 0, size.rows - 1);
    return {uint16_t(column), uint32_t(row)};
}

} // namespace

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
}

Selection::~Selection()
{
    ghostty_selection_gesture_free(gesture_, terminal_);
}

void Selection::press(const Size& size, QPointF position, qint64 timeNs, qint64 repeatIntervalNs)
{
    clear();
    setPosition(press_.get(), size, position);
    const auto time = uint64_t(timeNs);
    const auto interval = uint64_t(repeatIntervalNs);
    const double distance = size.cellWidth;
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &time);
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS,
                                        &interval);
    ghostty_selection_gesture_event_set(press_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &distance);
    apply(press_.get());
}

void Selection::drag(const Size& size, QPointF position, bool rectangle)
{
    setPosition(drag_.get(), size, position);
    const GhosttySelectionGestureGeometry geometry{uint32_t(size.columns), uint32_t(size.cellWidth), 0,
                                                   uint32_t(size.rows * size.cellHeight)};
    ghostty_selection_gesture_event_set(drag_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geometry);
    ghostty_selection_gesture_event_set(drag_.get(), GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &rectangle);
    apply(drag_.get());
}

void Selection::release()
{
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

void Selection::scroll(const Size& size, QPointF position, bool rectangle)
{
    const GhosttyPointCoordinate cell = cellAt(size, position);
    const GhosttySurfacePosition surface{position.x(), position.y()};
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

void Selection::clear()
{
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
    using FormatterHandle = UniqueHandle<GhosttyFormatter, ghostty_formatter_free>;
    const auto formatter = create<FormatterHandle>([this](const GhosttyAllocator* allocator, GhosttyFormatter* out) {
        return ghostty_formatter_terminal_new(allocator, out, terminal_);
    });
    // Lines that only wrapped at the edge come out whole, without the blanks
    // that fill the rest of a row.
    const GhosttyFormatterFormat plain = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    const bool yes = true;
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_EMIT, &plain);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_TRIM, &yes);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
    uint8_t* bytes = nullptr;
    size_t length = 0;
    if (ghostty_formatter_format_alloc(formatter.get(), nullptr, &bytes, &length) != GHOSTTY_SUCCESS)
        return {};
    const QString text = QString::fromUtf8(reinterpret_cast<const char*>(bytes), qsizetype(length));
    ghostty_free(nullptr, bytes, length);
    return text;
}

void Selection::setPosition(GhosttySelectionGestureEvent event, const Size& size, QPointF position)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    point.value.coordinate = cellAt(size, position);
    GhosttyGridRef cell{};
    ghostty_terminal_grid_ref(terminal_, point, &cell);
    const GhosttySurfacePosition surface{position.x(), position.y()};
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
