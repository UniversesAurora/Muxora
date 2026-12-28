#pragma once

#include "handles.hpp"

#include <terminal_core/terminal.hpp>

#include <string_view>

namespace terminal_core::detail {

// Where words end, when selecting them with the pointer and when moving by them.
inline constexpr std::u32string_view blanks{U"\0 \t", 3};
inline constexpr std::u32string_view wordSeparators = U"'\"\u2502`|:;,()[]{}<>$";

// Of what is shown, the nearest to pixels from the corner of its first cell.
// With a `shift` that includes the row below; see Terminal::pressSelection().
[[nodiscard]] GhosttyPointCoordinate shownCellAt(const Size& size, QPointF position, int shift = 0);

// Selecting with a pointer: by character, word or line, depending on the
// number of clicks, and on past the edge of the screen.
class Selection {
public:
    explicit Selection(GhosttyTerminal terminal);
    ~Selection();
    Selection(const Selection&) = delete;
    Selection& operator=(const Selection&) = delete;

    void press(const Size& size, QPointF position, qint64 timeNs, qint64 repeatIntervalNs, int shift);
    void drag(const Size& size, QPointF position, bool rectangle, int shift);
    void release();
    [[nodiscard]] int scrollDirection() const;
    void scroll(const Size& size, QPointF position, bool rectangle, int shift);
    void selectAll();
    bool selectOutput();
    void clear();
    [[nodiscard]] bool exists() const;
    [[nodiscard]] bool active() const { return selecting_ || exists(); }
    [[nodiscard]] QString text() const;

private:
    using EventHandle = UniqueHandle<GhosttySelectionGestureEvent, ghostty_selection_gesture_event_free>;

    void setPosition(GhosttySelectionGestureEvent event, const Size& size, QPointF position, int shift);
    void apply(GhosttySelectionGestureEvent event);

    GhosttyTerminal terminal_;
    GhosttySelectionGesture gesture_ = nullptr;
    EventHandle press_;
    EventHandle drag_;
    EventHandle release_;
    EventHandle tick_;
    bool selecting_ = false;
};

} // namespace terminal_core::detail
