#pragma once

#include "handles.hpp"

#include <terminal_core/terminal.hpp>

namespace terminal_core::detail {

// Selecting with a pointer: by character, word or line, depending on the
// number of clicks, and on past the edge of the screen.
class Selection {
public:
    explicit Selection(GhosttyTerminal terminal);
    ~Selection();
    Selection(const Selection&) = delete;
    Selection& operator=(const Selection&) = delete;

    void press(const Size& size, QPointF position, qint64 timeNs, qint64 repeatIntervalNs);
    void drag(const Size& size, QPointF position, bool rectangle);
    void release();
    [[nodiscard]] int scrollDirection() const;
    void scroll(const Size& size, QPointF position, bool rectangle);
    void selectAll();
    bool selectOutput();
    void clear();
    [[nodiscard]] bool exists() const;
    [[nodiscard]] QString text() const;

private:
    using EventHandle = UniqueHandle<GhosttySelectionGestureEvent, ghostty_selection_gesture_event_free>;

    void setPosition(GhosttySelectionGestureEvent event, const Size& size, QPointF position);
    void apply(GhosttySelectionGestureEvent event);

    GhosttyTerminal terminal_;
    GhosttySelectionGesture gesture_ = nullptr;
    EventHandle press_;
    EventHandle drag_;
    EventHandle release_;
    EventHandle tick_;
};

} // namespace terminal_core::detail
