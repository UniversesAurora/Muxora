#include "link_finder.hpp"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace terminal_view::detail {
namespace {

struct Position {
    int column;
    int row;
};

// Only what an address consists of, so that it ends where text of another
// script goes on without a space.
const QRegularExpression& addresses()
{
    static const QRegularExpression expression(
        uR"((?<![A-Za-z0-9])(?:https?://|file://|mailto:)(?=[A-Za-z0-9/\[])[A-Za-z0-9\-._~:/?#\[\]@!$&'()*+,;=%]+)"_s,
        QRegularExpression::CaseInsensitiveOption);
    return expression;
}

// Without the punctuation of the sentence around it.
qsizetype lengthOf(QStringView address)
{
    // How many more brackets close than open.
    qsizetype round = address.count(u')') - address.count(u'(');
    qsizetype square = address.count(u']') - address.count(u'[');
    const auto closes = [&address](QChar close, qsizetype& more) {
        return address.endsWith(close) && more > 0 && more--;
    };
    while (u".,;:!?'"_s.contains(address.back()) || closes(u')', round) || closes(u']', square))
        address.chop(1);
    return address.size();
}

Link linkOf(const QString& address, const QList<Position>& cells)
{
    Link link{address, {}};
    for (const Position& cell : cells) {
        if (link.cells.isEmpty() || link.cells.last().row != cell.row)
            link.cells.append({cell.row, cell.column, cell.column});
        link.cells.last().last = cell.column;
    }
    return link;
}

} // namespace

Link linkAt(const terminal_core::Frame& frame, int column, int row,
            const std::function<QString(int column, int row)>& addressAt)
{
    if (row < 0 || row >= frame.rows.size() || column < 0 || column >= frame.rows.at(row)->cells.size())
        return {};
    // The whole line, over all the rows it takes.
    int first = row;
    while (first > 0 && frame.rows.at(first - 1)->wraps)
        --first;
    int last = row;
    while (last + 1 < frame.rows.size() && frame.rows.at(last)->wraps)
        ++last;
    QString text;
    QList<Position> cells; // Of each character in the text.
    qsizetype at = 0;
    for (int y = first; y <= last; ++y) {
        const auto& line = frame.rows.at(y)->cells;
        for (int x = 0; x < line.size(); ++x) {
            if (y == row && x == column)
                at = cells.size();
            // Any character that is not in the first plane ends an address.
            const char32_t character = line.at(x).character;
            text += character > ' ' && character < 0x10000 ? QChar(char16_t(character)) : u' ';
            cells.append({x, y});
        }
    }

    const auto isLink = [&](qsizetype i) {
        return frame.rows.at(cells.at(i).row)->cells.at(cells.at(i).column).hyperlink;
    };
    if (isLink(at)) {
        const QString address = addressAt(column, row);
        const auto same = [&](qsizetype i) {
            return isLink(i) && addressAt(cells.at(i).column, cells.at(i).row) == address;
        };
        qsizetype begin = at;
        while (begin > 0 && same(begin - 1))
            --begin;
        qsizetype end = at + 1;
        while (end < cells.size() && same(end))
            ++end;
        return linkOf(address, cells.sliced(begin, end - begin));
    }
    for (const QRegularExpressionMatch& match : addresses().globalMatch(text)) {
        const qsizetype length = lengthOf(match.capturedView());
        if (at >= match.capturedStart() && at < match.capturedStart() + length)
            return linkOf(match.captured().first(length), cells.sliced(match.capturedStart(), length));
    }
    return {};
}

} // namespace terminal_view::detail
