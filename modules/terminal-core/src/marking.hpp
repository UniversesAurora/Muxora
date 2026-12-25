#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

#include <utility>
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
    bool move(const MarkCharacter& wanted, int count, bool again);
    void moveTo(int column, qint64 row);
    void select(MarkSelection selection);
    bool selectWord(bool big);
    QString goToWord();
    bool selectOver(MarkMotion motion, int count);
    void swapEnds();
    // Goes on from where the pointer has clicked, or from what something else
    // has selected.
    void put(int column, qint64 row);
    void takeOver();

    // Around whatever changes the text, by writing to it or only its size: what
    // is shown stays where it is. What was selected may be gone afterwards, and
    // then nothing is.
    void hold(bool writes);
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
    // The second half of a wide character and what is left free at the end of a
    // row where one did not fit are nothing to stop at.
    enum class Kind : quint8 { Blank, Separator, Word, Half, Gap };
    struct Step {
        Place place;
        bool newLine = false;
    };

    void read(qint64 row);
    [[nodiscard]] const std::vector<Kind>& kinds(qint64 row);
    [[nodiscard]] char32_t character(const Place& place);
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
    // Its first and last character.
    [[nodiscard]] std::optional<std::pair<Place, Place>> wordAt(const Place& place, bool big);
    [[nodiscard]] Place bracket(Place place);
    [[nodiscard]] Place paragraph(Place place, bool on);
    [[nodiscard]] Place prompt(Place place, bool on);
    [[nodiscard]] Place moved(Place place, MarkMotion motion);
    [[nodiscard]] Place moved(Place place, MarkMotion motion, int count);
    // Of motions that move what is shown.
    [[nodiscard]] std::optional<Place> scrolled(Place place, MarkMotion motion, int count);

    void begin();
    void readSize();
    [[nodiscard]] Place placeNow();
    // From where it was when lines wrapped elsewhere.
    void correct(TrackedCell& cell);
    // What is selected of the rows that a program can still write to.
    [[nodiscard]] QString changeableText();
    void put(const Place& place);
    void go(const Place& place);
    void selectBetween(const Place& first, const Place& last, MarkSelection selection);
    void show(qint64 row);
    void scrollTo(qint64 firstRow);
    void apply();

    GhosttyTerminal terminal_;
    GhosttyTerminalScreen screen_ = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    MarkSelection selection_ = MarkSelection::None;
    TrackedCell mark_;
    TrackedCell anchor_; // The other end of the selection.
    TrackedCell before_; // To go back to.
    TrackedCell first_;  // Where what is selected begins.
    // Between hold() and check().
    TrackedCell top_; // The first row shown.
    TrackedCell changeable_; // Where changeableText() begins.
    std::optional<QString> textBefore_;
    int wantedColumn_ = 0; // Of moves up and down, also over shorter lines.

    // Only while moving.
    int columns_ = 0;
    int rows_ = 0;
    qint64 lastRow_ = 0;
    qint64 readRow_ = -1;
    std::vector<Kind> kinds_; // Of that row, as the next one.
    std::vector<char32_t> characters_;
};

} // namespace terminal_core::detail
