#include "highlighter.hpp"

#include <utility>

namespace terminal_core::detail {

Highlighter::Highlighter(QList<HighlightRule> rules)
    : rules_(std::move(rules))
{
}

void Highlighter::apply(Frame& frame)
{
    const auto before = std::exchange(lines_, {});
    for (qsizetype first = 0; first < frame.rows.size();) {
        qsizetype end = first + 1;
        while (end < frame.rows.size() && frame.rows.at(end - 1)->wraps)
            ++end;
        const Rows plain = frame.rows.sliced(first, end - first);
        Line line = before.value(plain.first().get());
        if (line.plain != plain)
            line = {plain, highlighted(plain, frame)};
        std::ranges::copy(line.shown, frame.rows.begin() + first);
        lines_.insert(plain.first().get(), std::move(line));
        first = end;
    }
}

Highlighter::Rows Highlighter::highlighted(const Rows& line, const Frame& frame) const
{
    struct Position {
        qsizetype row;
        qsizetype column;
    };
    QString text;
    QList<Position> positions; // Of each character in the text.
    for (qsizetype row = 0; row < line.size(); ++row) {
        const QList<Cell>& cells = line.at(row)->cells;
        for (qsizetype column = 0; column < cells.size(); ++column) {
            const Cell& cell = cells.at(column);
            if (cell.columns == 0)
                continue;
            const auto cluster = line.at(row)->clusters.constFind(int(column));
            if (cluster != line.at(row)->clusters.cend())
                text += *cluster;
            else
                text += QChar::fromUcs4(cell.character ? cell.character : U' ');
            positions.resize(text.size(), {row, column});
        }
    }
    while (text.endsWith(u' '))
        text.chop(1);

    QList<std::shared_ptr<Row>> changed(line.size());
    for (const HighlightRule& rule : rules_) {
        for (const QRegularExpressionMatch& match : rule.match.globalMatchView(text)) {
            for (qsizetype i = match.capturedStart(); i < match.capturedEnd(); ++i) {
                const auto [row, column] = positions.at(i);
                if (!changed.at(row))
                    changed[row] = std::make_shared<Row>(*line.at(row));
                Cell& cell = changed.at(row)->cells[column];
                if (cell.attributes & Cell::Inverse) {
                    const Rgb background = cell.background ? cell.background : frame.background;
                    cell.background = cell.foreground ? cell.foreground : frame.foreground;
                    cell.foreground = background;
                    cell.attributes &= quint8(~Cell::Inverse);
                }
                if (rule.foreground)
                    cell.foreground = rule.foreground;
                if (rule.background)
                    cell.background = rule.background;
            }
        }
    }
    Rows result = line;
    for (qsizetype row = 0; row < line.size(); ++row) {
        if (changed.at(row))
            result[row] = changed.at(row);
    }
    return result;
}

} // namespace terminal_core::detail
