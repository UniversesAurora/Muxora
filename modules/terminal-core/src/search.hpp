#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

#include <deque>

namespace terminal_core::detail {

// Looks for text in history and screen, a bounded piece at a time and the
// newest first. What is in the history stays as it is, so its matches are
// kept; the screen is looked through again whenever it may have changed.
class Search {
public:
    Search(GhosttyTerminal terminal, const QRegularExpression& pattern);

    // The program has written.
    void changed() { screenChanged_ = true; }
    // After any other change, all is looked through again.
    void restart();

    // Takes notice of what was written, and looks on. False once all is seen.
    bool advance();
    // Looks from a row on at once, without advance(). The first and the last
    // cell of each match, from the oldest.
    [[nodiscard]] QList<std::pair<GhosttyPointCoordinate, GhosttyPointCoordinate>> all(qint64 firstRow, qsizetype most) const;
    // The next match from the one that was gone to last, or from a cell of the
    // terminal. From there it may not be known yet, as long as advance() has
    // more to do. Returns where it begins.
    std::optional<GhosttyPointCoordinate> select(bool newer, const std::optional<GhosttyPointCoordinate>& from = {});
    [[nodiscard]] SearchProgress progress() const;
    // From the top of the history, each once.
    [[nodiscard]] QList<qint64> rows(qint64 apart) const;
    // By row of what the terminal shows, as of the last advance().
    [[nodiscard]] QHash<int, QList<Match>> shown(int columns, int rows) const;

private:
    struct Position {
        qint64 row = 0; // Counted from the first that there ever was.
        int column = 0;
        friend auto operator<=>(const Position&, const Position&) = default;
    };
    struct Found {
        Position first, last;
    };

    // The steps of advance().
    void lookAtScreen();
    void lookAhead();
    void lookBack();
    [[nodiscard]] bool complete() const { return !screenChanged_ && end_ == settled_ && begin_ == gone_; }
    void look(qint64 firstRow, qint64 endRow, std::deque<Found>& found, bool before) const;
    // Of the line that the row belongs to.
    [[nodiscard]] qint64 firstRowOf(qint64 row, qint64 limit) const;
    [[nodiscard]] qsizetype count() const { return qsizetype(history_.size() + screen_.size()); }
    [[nodiscard]] const Found& at(qsizetype index) const;
    // The first one that does not end before a position.
    [[nodiscard]] qsizetype indexFrom(const Position& position) const;
    [[nodiscard]] qsizetype selected() const; // -1 when it is not there any more.

    GhosttyTerminal terminal_;
    QRegularExpression pattern_;
    std::deque<Found> history_;
    std::deque<Found> screen_;
    qint64 begin_ = 0; // Rows of the history looked through: from here
    qint64 end_ = 0;   // to before this one.
    qint64 settled_ = 0; // Where the lines begin that count as the screen.
    qint64 gone_ = 0;  // Rows that the history has dropped.
    bool screenChanged_ = true;
    // On the last row of the history, to see how many it drops.
    TrackedCell anchor_;
    qint64 anchorRow_ = -1;
    TrackedCell selection_; // Where the match begins that was gone to.
};

// Rows of frames with their matches. Like the frames themselves, it keeps the
// objects of rows that stay the same.
class MarkedRows {
public:
    void apply(Frame& frame, const QHash<int, QList<Match>>& matches);

private:
    QHash<const Row*, std::pair<std::shared_ptr<const Row>, std::shared_ptr<const Row>>> rows_; // Plain and marked.
};

} // namespace terminal_core::detail
