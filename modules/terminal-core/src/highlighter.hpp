#pragma once

#include <terminal_core/terminal.hpp>

namespace terminal_core::detail {

// Gives text that matches a rule its colours. Rows that stay the same keep
// their objects, and are not looked through again.
class Highlighter {
public:
    explicit Highlighter(QList<HighlightRule> rules);

    void apply(Frame& frame);

private:
    using Rows = QList<std::shared_ptr<const Row>>;
    [[nodiscard]] Rows highlighted(const Rows& line, const Frame& frame) const;

    QList<HighlightRule> rules_;
    struct Line {
        Rows plain; // One that wraps takes several.
        Rows shown;
    };
    QHash<const Row*, Line> lines_; // By their first row.
};

} // namespace terminal_core::detail
