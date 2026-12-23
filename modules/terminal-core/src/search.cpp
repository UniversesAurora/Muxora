#include "search.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace terminal_core::detail {
namespace {

// Of the history in one step, which takes about a millisecond.
constexpr qint64 rowsPerStep = 128;
// A line that takes more rows is looked through in parts.
constexpr qint64 longestLine = 256;

GhosttyPoint pointAt(int column, qint64 row)
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_SCREEN;
    point.value.coordinate = {uint16_t(column), uint32_t(row)};
    return point;
}

template <typename T>
T get(GhosttyTerminal terminal, GhosttyTerminalData data)
{
    T value{};
    ghostty_terminal_get(terminal, data, &value);
    return value;
}

qint64 historyRows(GhosttyTerminal terminal)
{
    return qint64(get<size_t>(terminal, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS));
}

template <typename Tracked>
void track(Tracked& tracked, GhosttyTerminal terminal, const GhosttyPoint& point)
{
    if (tracked)
        ghostty_tracked_grid_ref_set(tracked.get(), terminal, point);
    else
        tracked = create<Tracked>([&](const GhosttyAllocator*, GhosttyTrackedGridRef* out) {
            return ghostty_terminal_grid_ref_track(terminal, point, out);
        });
}

std::optional<GhosttyPointCoordinate> pointOf(GhosttyTrackedGridRef tracked)
{
    GhosttyPointCoordinate point{};
    if (!tracked || ghostty_tracked_grid_ref_point(tracked, GHOSTTY_POINT_TAG_SCREEN, &point) != GHOSTTY_SUCCESS)
        return std::nullopt;
    return point;
}

// Of one row, with the column of each character.
void appendText(GhosttyTerminal terminal, qint64 row, int columns, QString& text, QList<int>& columnsOfText)
{
    GhosttyGridRef ref{};
    ghostty_terminal_grid_ref(terminal, pointAt(0, row), &ref);
    qsizetype length = text.size(); // Without the blanks at the end.
    for (int column = 0; column < columns; ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        std::array<uint32_t, 16> characters{' '};
        size_t count = 1;
        if (cell != 0) {
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            GhosttyCellContentTag content = GHOSTTY_CELL_CONTENT_CODEPOINT;
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CONTENT_TAG, &content);
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
                continue;
            if (content == GHOSTTY_CELL_CONTENT_CODEPOINT_GRAPHEME)
                ghostty_grid_ref_graphemes(&ref, characters.data(), characters.size(), &count);
            else if (content == GHOSTTY_CELL_CONTENT_CODEPOINT)
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, characters.data());
            if (characters[0] == 0)
                characters[0] = ' ';
        }
        for (size_t i = 0; i < std::min(count, characters.size()); ++i)
            text += QChar::fromUcs4(characters[i]);
        columnsOfText.resize(text.size(), column);
        if (characters[0] != ' ')
            length = text.size();
    }
    text.truncate(length);
    columnsOfText.resize(length);
}

} // namespace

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

bool Search::wraps(qint64 row) const
{
    GhosttyGridRef ref{};
    GhosttyRow data{};
    bool wraps = false;
    ghostty_terminal_grid_ref(terminal_, pointAt(0, row - gone_), &ref);
    ghostty_grid_ref_row(&ref, &data);
    ghostty_row_get(data, GHOSTTY_ROW_DATA_WRAP, &wraps);
    return wraps;
}

qint64 Search::firstRowOf(qint64 row, qint64 limit) const
{
    limit = std::max(limit, row - longestLine);
    while (row > limit && wraps(row - 1))
        --row;
    return row;
}

void Search::look(qint64 firstRow, qint64 endRow, std::deque<Found>& found, bool before)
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
            goesOn = wraps(row);
            appendText(terminal_, row - gone_, columns, text, columnsOfText);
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

void Search::lookAtScreen()
{
    const qint64 history = historyRows(terminal_);
    // The history drops its oldest rows, and may be cleared altogether.
    if (anchorRow_ >= 0) {
        const auto anchor = pointOf(anchor_.get());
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
    const auto point = pointOf(selection_.get());
    if (!point)
        return -1;
    const Position start{gone_ + point->y, point->x};
    const qsizetype index = indexFrom(start);
    return index < count() && at(index).first == start ? index : -1;
}

std::optional<qint64> Search::select(bool newer)
{
    if (screenChanged_)
        lookAtScreen();
    if (count() == 0)
        return std::nullopt;
    qsizetype index = newer ? 0 : count() - 1;
    if (const auto point = pointOf(selection_.get())) {
        // From where the last one was, though it may have been written over.
        const Position start{gone_ + point->y, point->x};
        const qsizetype next = indexFrom(start);
        const bool there = next < count() && at(next).first == start;
        index = ((newer ? next + there : next - 1) + count()) % count();
    }
    const Position& start = at(index).first;
    track(selection_, terminal_, pointAt(start.column, start.row - gone_));
    return start.row - gone_;
}

SearchProgress Search::progress() const
{
    const qsizetype index = selected();
    return {count(), index < 0 ? -1 : count() - 1 - index, complete()};
}

QHash<int, QList<Match>> Search::shown(const Size& size) const
{
    const qint64 top = gone_ + qint64(get<GhosttyTerminalScrollbar>(terminal_, GHOSTTY_TERMINAL_DATA_SCROLLBAR).offset);
    const qsizetype current = selected();
    QHash<int, QList<Match>> result;
    for (qsizetype i = indexFrom({top, 0}); i < count() && at(i).first.row < top + size.rows; ++i) {
        const auto& [first, last] = at(i);
        // One that begins above what is shown, or ends below, shows in part.
        for (qint64 row = std::max(first.row, top); row <= std::min(last.row, top + size.rows - 1); ++row)
            result[int(row - top)] << Match{row == first.row ? first.column : 0, row == last.row ? last.column : size.columns - 1, i == current};
    }
    return result;
}

void MarkedRows::apply(Frame& frame, const QHash<int, QList<Match>>& matches)
{
    const auto before = std::exchange(rows_, {});
    for (auto match = matches.begin(); match != matches.end(); ++match) {
        std::shared_ptr<const Row>& row = frame.rows[match.key()];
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
