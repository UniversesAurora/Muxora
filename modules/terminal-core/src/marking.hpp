#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

#include <vector>

namespace terminal_core::detail {

// A place of the user's own in history and screen that keys move, with the text
// selected from there. It stays on its text while the program goes on writing.
class Marking {
public:
    // Starts at the cursor of the program, or else at the first text shown.
    explicit Marking(GhosttyTerminal terminal);

    [[nodiscard]] MarkSelection selection() const { return selection_; }
    void move(MarkMotion motion, int count);
    void moveTo(int column, qint64 row);
    void select(MarkSelection selection);
    void swapEnds();
    // Goes on from where the pointer has clicked, or from what something else
    // has selected.
    void put(int column, qint64 row);
    void takeOver();

    // Around whatever changes the text: what is shown stays where it is. What
    // was selected may be gone afterwards, and then nothing is.
    void hold();
    void check();

    [[nodiscard]] std::optional<GhosttyPointCoordinate> place() const { return pointOf(mark_); }
    // Until settle(), the place can be gone back to.
    void remember();
    void goBack();
    void settle() { before_.reset(); }

private:
    struct Place {
        qint64 row = 0;
        int column = 0;
        friend auto operator<=>(const Place&, const Place&) = default;
    };
    // The second half of a wide character and what is left free before one that
    // did not fit are nothing to stop at.
    enum class Kind : quint8 { Blank, Separator, Word, Filler };
    struct Step {
        Place place;
        bool newLine = false;
    };

    [[nodiscard]] const std::vector<Kind>& kinds(qint64 row);
    [[nodiscard]] Kind kind(const Place& place, bool big = false);
    [[nodiscard]] bool blank(qint64 row);
    [[nodiscard]] int firstText(qint64 row);
    [[nodiscard]] int lastText(qint64 row);
    [[nodiscard]] Place snapped(Place place);
    [[nodiscard]] std::optional<Step> next(const Place& place);
    [[nodiscard]] std::optional<Step> previous(const Place& place);
    [[nodiscard]] qint64 firstRowOfLine(qint64 row) const;
    [[nodiscard]] qint64 lastRowOfLine(qint64 row) const;
    [[nodiscard]] Place wordStart(Place place, bool big);
    [[nodiscard]] Place wordEnd(Place place, bool big);
    [[nodiscard]] Place wordBack(Place place, bool big);
    [[nodiscard]] Place moved(Place place, MarkMotion motion);

    void begin();
    void readSize();
    void put(const Place& place);
    void show(qint64 row);
    void scrollTo(qint64 firstRow);
    void apply();

    GhosttyTerminal terminal_;
    GhosttyTerminalScreen screen_ = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    MarkSelection selection_ = MarkSelection::None;
    TrackedCell mark_;
    TrackedCell anchor_; // The other end of the selection.
    TrackedCell before_; // To go back to.
    TrackedCell top_;    // The first row shown, between hold() and check().
    int wantedColumn_ = 0; // Of moves up and down, also over shorter lines.

    // Only while moving.
    int columns_ = 0;
    int rows_ = 0;
    qint64 lastRow_ = 0;
    qint64 readRow_ = -1;
    std::vector<Kind> kinds_; // Of that row.
};

} // namespace terminal_core::detail
