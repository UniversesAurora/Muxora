#pragma once

#include "handles.hpp"

#include <terminal_core/terminal.hpp>

namespace terminal_core::detail {

// Looks for a text in history and screen, a bounded piece at a time.
class Search {
public:
    Search(GhosttyTerminal terminal, const QString& text);

    // Takes notice of what was written, and looks on. False once all is seen.
    bool advance();
    bool select(bool newer);
    [[nodiscard]] SearchProgress progress() const;
    // By row of what the terminal shows, as of the last advance().
    [[nodiscard]] QHash<int, QList<Match>> shown(const Size& size) const;

private:
    using Handle = UniqueHandle<GhosttySearch, ghostty_search_free>;

    GhosttyTerminal terminal_;
    Handle search_;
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
