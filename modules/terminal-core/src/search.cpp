#include "search.hpp"

#include <algorithm>
#include <ranges>
#include <utility>

namespace terminal_core::detail {
namespace {

// Of the history in one step, which takes about a millisecond.
constexpr qint64 rowsPerStep = 128;
// A line that takes more rows is looked through in parts.
constexpr qint64 longestLine = 256;

} // namespace

void appendText(GhosttyTerminal terminal, qint64 row, int firstColumn, int endColumn, QString& text, QList<int>* columnsOfText)
{
    GhosttyGridRef ref = cellAt(terminal, 0, row);
    qsizetype length = text.size(); // Without the blanks at the end.
    for (int column = firstColumn; column < endColumn; ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        const qsizetype before = text.size();
        if (cell != 0 && !appendCell(ref, cell, text))
            continue;
        if (text.size() == before)
            text += u' ';
        if (columnsOfText)
            columnsOfText->resize(text.size(), column);
        if (text[before] != u' ')
            length = text.size();
    }
    text.truncate(length);
    if (columnsOfText)
        columnsOfText->resize(length);
}

Search::Search(GhosttyTerminal terminal, const QRegularExpression& pattern)
    : terminal_(terminal)
    , pattern_(pattern)
{
    restart();
}

void Search::restart()
{
    history_.clear();
    begin_ = end_ = settled_ = firstRowOf(gone_ + historyRows(terminal_), gone_);
    anchorRow_ = -1;
    screenChanged_ = true;
}

qint64 Search::firstRowOf(qint64 row, qint64 limit) const
{
    limit = std::max(limit, row - longestLine);
    while (row > limit && wraps(terminal_, row - 1 - gone_))
        --row;
    return row;
}

void Search::look(qint64 firstRow, qint64 endRow, std::deque<Found>& found, bool before) const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    std::deque<Found> added;
    QString text;
    QList<int> columnsOfText;
    QList<qsizetype> starts; // Of the rows, in the text.
    for (qint64 row = firstRow; row < endRow;) {
        const qint64 first = row;
        text.clear();
        columnsOfText.clear();
        starts.clear();
        bool goesOn = true;
        while (goesOn) {
            starts << text.size();
            goesOn = wraps(terminal_, row - gone_);
            appendText(terminal_, row - gone_, 0, columns, text, &columnsOfText);
            ++row;
            goesOn = goesOn && row < endRow && row - first < longestLine;
        }
        const auto position = [&](qsizetype index) {
            const auto next = std::upper_bound(starts.cbegin(), starts.cend(), index);
            return Position{first + (next - starts.cbegin()) - 1, columnsOfText.at(index)};
        };
        for (auto matches = pattern_.globalMatchView(text); matches.hasNext();) {
            const auto match = matches.next();
            if (match.capturedLength() > 0)
                added.push_back({position(match.capturedStart()), position(match.capturedEnd() - 1)});
        }
    }
    found.insert(before ? found.begin() : found.end(), added.begin(), added.end());
}

bool Search::advance()
{
    if (screenChanged_)
        lookAtScreen();
    else if (end_ < settled_)
        lookAhead();
    else if (begin_ > gone_)
        lookBack();
    return !complete();
}

QList<std::pair<GhosttyPointCoordinate, GhosttyPointCoordinate>> Search::all(qint64 firstRow, qsizetype most) const
{
    const qint64 end = qint64(get<size_t>(terminal_, GHOSTTY_TERMINAL_DATA_TOTAL_ROWS));
    std::deque<Found> found;
    for (qint64 row = firstRow < end ? firstRowOf(firstRow, 0) : end; row < end && qsizetype(found.size()) < most;) {
        const qint64 next = end - row > rowsPerStep ? firstRowOf(row + rowsPerStep, row + 1) : end;
        look(row, next, found, false);
        while (!found.empty() && found.front().first.row < firstRow) // The line may begin above.
            found.pop_front();
        row = next;
    }
    QList<std::pair<GhosttyPointCoordinate, GhosttyPointCoordinate>> result;
    const auto point = [](const Position& position) { return GhosttyPointCoordinate{uint16_t(position.column), uint32_t(position.row)}; };
    for (const Found& each : found | std::views::take(most))
        result.append({point(each.first), point(each.last)});
    return result;
}

void Search::lookAtScreen()
{
    const qint64 history = historyRows(terminal_);
    // The history drops its oldest rows, and may be cleared altogether.
    if (anchorRow_ >= 0) {
        const auto anchor = pointOf(anchor_);
        if (anchor)
            gone_ = anchorRow_ - anchor->y;
        if (!anchor || gone_ + history < end_)
            restart();
    }
    begin_ = std::max(begin_, gone_);
    end_ = std::max(end_, gone_);
    while (!history_.empty() && history_.front().first.row < gone_)
        history_.pop_front();
    if (history > 0) {
        anchorRow_ = gone_ + history - 1;
        track(anchor_, terminal_, pointAt(0, history - 1));
    }
    // A line that is still partly on the screen belongs to that.
    settled_ = std::max(end_, firstRowOf(gone_ + history, gone_));
    screen_.clear();
    look(settled_, gone_ + qint64(get<size_t>(terminal_, GHOSTTY_TERMINAL_DATA_TOTAL_ROWS)), screen_, false);
    screenChanged_ = false;
}

void Search::lookAhead()
{
    const qint64 end = settled_ - end_ > rowsPerStep ? firstRowOf(end_ + rowsPerStep, end_ + 1) : settled_;
    look(end_, end, history_, false);
    end_ = end;
}

void Search::lookBack()
{
    const qint64 begin = firstRowOf(std::max(gone_, begin_ - rowsPerStep), gone_);
    look(begin, begin_, history_, true);
    begin_ = begin;
}

const Search::Found& Search::at(qsizetype index) const
{
    const auto old = qsizetype(history_.size());
    return index < old ? history_.at(size_t(index)) : screen_.at(size_t(index - old));
}

qsizetype Search::indexFrom(const Position& position) const
{
    qsizetype low = 0, high = count();
    while (low < high) {
        const qsizetype middle = (low + high) / 2;
        if (at(middle).last < position)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

qsizetype Search::selected() const
{
    const auto point = pointOf(selection_);
    if (!point)
        return -1;
    const Position start{gone_ + point->y, point->x};
    const qsizetype index = indexFrom(start);
    return index < count() && at(index).first == start ? index : -1;
}

std::optional<GhosttyPointCoordinate> Search::select(bool newer, const std::optional<GhosttyPointCoordinate>& from)
{
    if (screenChanged_)
        lookAtScreen();
    if (count() == 0)
        return std::nullopt;
    qsizetype index = newer ? 0 : count() - 1;
    if (const auto point = from ? from : pointOf(selection_)) {
        // From where the last one was, though it may have been written over.
        const Position start{gone_ + point->y, point->x};
        const qsizetype around = indexFrom(start);
        const bool there = around < count();
        index = newer ? around + (there && at(around).first <= start) : around - !(there && at(around).first < start);
        const bool round = index < 0 || index == count();
        if (from && !complete() && (round || end_ < settled_ || start.row < begin_))
            return std::nullopt;
        index = (index + count()) % count();
    }
    const Position& start = at(index).first;
    track(selection_, terminal_, pointAt(start.column, start.row - gone_));
    return GhosttyPointCoordinate{uint16_t(start.column), uint32_t(start.row - gone_)};
}

SearchProgress Search::progress() const
{
    const qsizetype index = selected();
    return {count(), index < 0 ? -1 : count() - 1 - index, complete()};
}

QList<qint64> Search::rows(qint64 apart) const
{
    QList<qint64> rows;
    for (qsizetype i = indexFrom({gone_, 0}); i < count();) {
        const qint64 row = at(i).first.row;
        rows.append(std::max<qint64>(row - gone_, 0));
        i = std::max(i + 1, indexFrom({row + apart, 0}));
    }
    return rows;
}

QHash<int, QList<Match>> Search::shown(int columns, int rows) const
{
    const qint64 top = gone_ + shownRow(terminal_);
    const qsizetype current = selected();
    QHash<int, QList<Match>> result;
    for (qsizetype i = indexFrom({top, 0}); i < count() && at(i).first.row < top + rows; ++i) {
        const auto& [first, last] = at(i);
        // One that begins above what is shown, or ends below, shows in part.
        for (qint64 row = std::max(first.row, top); row <= std::min(last.row, top + rows - 1); ++row)
            result[int(row - top)] << Match{row == first.row ? first.column : 0, row == last.row ? last.column : columns - 1, i == current};
    }
    return result;
}

void MarkedRows::apply(Frame& frame, const QHash<int, QList<Match>>& matches)
{
    const auto before = std::exchange(rows_, {});
    for (auto match = matches.begin(); match != matches.end(); ++match) {
        std::shared_ptr<const Row>& row = frame.row(match.key());
        auto marked = before.value(row.get()).second;
        if (!marked || marked->matches != *match) {
            Row changed = *row;
            changed.matches = *match;
            marked = std::make_shared<const Row>(std::move(changed));
        }
        rows_.insert(row.get(), {row, marked});
        row = marked;
    }
}

} // namespace terminal_core::detail
