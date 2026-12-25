#include "marking.hpp"

#include "selection.hpp"

#include <algorithm>

namespace terminal_core::detail {

Marking::Marking(GhosttyTerminal terminal)
    : terminal_(terminal)
{
    begin();
}

void Marking::begin()
{
    readSize();
    screen_ = get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN);
    select(MarkSelection::None);
    settle();
    const qint64 top = shownRow(terminal_);
    Place place{cursorRow(terminal_), get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X)};
    if (place.row >= top + rows_) {
        place = {top, 0};
        while (place.row < top + rows_ - 1 && blank(place.row))
            ++place.row;
        place = blank(place.row) ? Place{top, 0} : Place{place.row, firstText(place.row)};
    }
    put(snapped(place));
    wantedColumn_ = place.column;
}

void Marking::readSize()
{
    columns_ = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    rows_ = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_ROWS);
    readRow_ = -1;
    // Nothing to see below what was written.
    lastRow_ = qint64(get<size_t>(terminal_, GHOSTTY_TERMINAL_DATA_TOTAL_ROWS)) - 1;
    const qint64 cursor = cursorRow(terminal_);
    while (lastRow_ > cursor && blank(lastRow_))
        --lastRow_;
}

const std::vector<Marking::Kind>& Marking::kinds(qint64 row)
{
    if (row == readRow_)
        return kinds_;
    readRow_ = row;
    kinds_.assign(size_t(columns_), Kind::Blank);
    GhosttyGridRef ref = cellAt(terminal_, 0, row);
    for (int column = 0; column < columns_; ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        if (cell == 0)
            continue;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        uint32_t character = 0;
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &character);
        if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
            kinds_[size_t(column)] = Kind::Filler;
        else if (blanks.find(char32_t(character)) == blanks.npos)
            kinds_[size_t(column)] = wordSeparators.find(char32_t(character)) == wordSeparators.npos ? Kind::Word : Kind::Separator;
    }
    return kinds_;
}

Marking::Kind Marking::kind(const Place& place, bool big)
{
    const Kind kind = kinds(place.row)[size_t(place.column)];
    return big && kind == Kind::Separator ? Kind::Word : kind;
}

bool Marking::blank(qint64 row)
{
    return std::ranges::all_of(kinds(row), [](Kind kind) { return kind == Kind::Blank; });
}

int Marking::firstText(qint64 row)
{
    const auto& cells = kinds(row);
    const auto found = std::ranges::find_if(cells, [](Kind kind) { return kind != Kind::Blank; });
    return found == cells.end() ? 0 : int(found - cells.begin());
}

int Marking::lastText(qint64 row)
{
    const auto& cells = kinds(row);
    int column = columns_ - 1;
    while (column > 0 && (cells[size_t(column)] == Kind::Blank || cells[size_t(column)] == Kind::Filler))
        --column;
    return column;
}

Marking::Place Marking::snapped(Place place)
{
    while (place.column > 0 && kind(place) == Kind::Filler)
        --place.column;
    return place;
}

std::optional<Marking::Step> Marking::next(const Place& place)
{
    Place next = place;
    while (++next.column < columns_) {
        if (kind(next) != Kind::Filler)
            return Step{next, false};
    }
    if (place.row >= lastRow_)
        return std::nullopt;
    return Step{{place.row + 1, 0}, !wraps(terminal_, place.row)};
}

std::optional<Marking::Step> Marking::previous(const Place& place)
{
    if (place.column > 0)
        return Step{snapped({place.row, place.column - 1}), false};
    if (place.row == 0)
        return std::nullopt;
    return Step{snapped({place.row - 1, columns_ - 1}), !wraps(terminal_, place.row - 1)};
}

qint64 Marking::firstRowOfLine(qint64 row) const
{
    while (row > 0 && wraps(terminal_, row - 1))
        --row;
    return row;
}

qint64 Marking::lastRowOfLine(qint64 row) const
{
    while (row < lastRow_ && wraps(terminal_, row))
        ++row;
    return row;
}

Marking::Place Marking::wordStart(Place place, bool big)
{
    const Kind first = kind(place, big);
    bool left = false;
    Place text = place; // The last there is, for want of another word.
    while (const auto step = next(place)) {
        place = step->place;
        const Kind here = kind(place, big);
        left = left || step->newLine || here != first;
        if (here == Kind::Blank)
            continue;
        if (left)
            return place;
        text = place;
    }
    return text;
}

Marking::Place Marking::wordEnd(Place place, bool big)
{
    const Place start = place;
    do {
        const auto step = next(place);
        if (!step)
            return start;
        place = step->place;
    } while (kind(place) == Kind::Blank);
    const Kind word = kind(place, big);
    for (auto step = next(place); step && !step->newLine && kind(step->place, big) == word; step = next(place))
        place = step->place;
    return place;
}

Marking::Place Marking::wordBack(Place place, bool big)
{
    const Place start = place;
    do {
        const auto step = previous(place);
        if (!step)
            return start;
        place = step->place;
    } while (kind(place) == Kind::Blank);
    const Kind word = kind(place, big);
    for (auto step = previous(place); step && !step->newLine && kind(step->place, big) == word; step = previous(place))
        place = step->place;
    return place;
}

Marking::Place Marking::moved(Place place, MarkMotion motion)
{
    const auto startOf = [this](qint64 row) { return Place{row, firstText(row)}; };
    switch (motion) {
    case MarkMotion::Left:
        if (const auto step = previous(place); step && !step->newLine)
            return step->place;
        return place;
    case MarkMotion::Right:
        if (const auto step = next(place); step && !step->newLine)
            return step->place;
        return place;
    case MarkMotion::Up: return {std::max(place.row - 1, qint64(0)), wantedColumn_};
    case MarkMotion::Down: return {std::min(place.row + 1, lastRow_), wantedColumn_};
    case MarkMotion::WordStart: return wordStart(place, false);
    case MarkMotion::WordEnd: return wordEnd(place, false);
    case MarkMotion::WordBack: return wordBack(place, false);
    case MarkMotion::BigWordStart: return wordStart(place, true);
    case MarkMotion::BigWordEnd: return wordEnd(place, true);
    case MarkMotion::BigWordBack: return wordBack(place, true);
    case MarkMotion::LineStart: return {firstRowOfLine(place.row), 0};
    case MarkMotion::LineText: {
        const qint64 last = lastRowOfLine(place.row);
        qint64 row = firstRowOfLine(place.row);
        while (row < last && blank(row))
            ++row;
        return startOf(row);
    }
    case MarkMotion::LineEnd: {
        const qint64 row = lastRowOfLine(place.row);
        return {row, lastText(row)};
    }
    case MarkMotion::ShownTop: return startOf(std::min(shownRow(terminal_), lastRow_));
    case MarkMotion::ShownMiddle: return startOf(std::min(shownRow(terminal_) + (rows_ - 1) / 2, lastRow_));
    case MarkMotion::ShownBottom: return startOf(std::min(shownRow(terminal_) + rows_ - 1, lastRow_));
    case MarkMotion::Top: return startOf(0);
    case MarkMotion::Bottom: return startOf(lastRow_);
    case MarkMotion::HalfPageUp:
    case MarkMotion::HalfPageDown:
    case MarkMotion::PageUp:
    case MarkMotion::PageDown: break; // By rows, in move().
    }
    Q_UNREACHABLE_RETURN(place);
}

void Marking::move(MarkMotion motion, int count)
{
    const auto from = pointOf(mark_);
    Q_ASSERT(from && count > 0); // check() sees to it.
    readSize();
    Place place{from->y, from->x};
    const bool half = motion == MarkMotion::HalfPageUp || motion == MarkMotion::HalfPageDown;
    const bool pageUp = motion == MarkMotion::PageUp || motion == MarkMotion::HalfPageUp;
    const bool page = pageUp || motion == MarkMotion::PageDown || motion == MarkMotion::HalfPageDown;
    if (page) {
        // What is shown moves along, so the place stays where it was in there.
        const qint64 rows = qint64(half ? std::max(rows_ / 2, 1) : rows_) * count * (pageUp ? -1 : 1);
        scrollTo(shownRow(terminal_) + rows);
        place = {std::clamp(place.row + rows, qint64(0), lastRow_), wantedColumn_};
    } else {
        for (int i = 0; i < count; ++i) {
            const Place before = place;
            place = moved(place, motion);
            if (place == before)
                break;
        }
    }
    place.column = std::min(place.column, columns_ - 1);
    if (!page && motion != MarkMotion::Up && motion != MarkMotion::Down)
        wantedColumn_ = place.column;
    put(snapped(place));
    show(place.row);
    apply();
}

void Marking::moveTo(int column, qint64 row)
{
    readSize();
    put(snapped({row, column}));
    wantedColumn_ = column;
    apply();
}

void Marking::select(MarkSelection selection)
{
    if (selection_ == MarkSelection::None && selection != MarkSelection::None) {
        const auto place = pointOf(mark_);
        Q_ASSERT(place);
        track(anchor_, terminal_, pointAt(place->x, place->y));
    }
    selection_ = selection;
    readSize();
    apply();
}

void Marking::swapEnds()
{
    if (selection_ == MarkSelection::None)
        return;
    std::swap(mark_, anchor_);
    const auto place = pointOf(mark_);
    Q_ASSERT(place);
    wantedColumn_ = place->x;
    readSize();
    show(place->y);
}

void Marking::takeOver(int column, qint64 row)
{
    readSize();
    GhosttySelection selected{};
    GhosttyPointCoordinate start{}, end{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selected) == GHOSTTY_SUCCESS
        && ghostty_terminal_point_from_grid_ref(terminal_, &selected.start, GHOSTTY_POINT_TAG_SCREEN, &start) == GHOSTTY_SUCCESS
        && ghostty_terminal_point_from_grid_ref(terminal_, &selected.end, GHOSTTY_POINT_TAG_SCREEN, &end) == GHOSTTY_SUCCESS) {
        selection_ = selected.rectangle ? MarkSelection::Block : MarkSelection::Characters;
        track(anchor_, terminal_, pointAt(start.x, start.y));
        put(snapped({end.y, end.x}));
        wantedColumn_ = end.x;
        return;
    }
    selection_ = MarkSelection::None;
    put(snapped({row, column}));
    wantedColumn_ = column;
}

void Marking::hold()
{
    track(top_, terminal_, pointAt(0, shownRow(terminal_)));
}

void Marking::check()
{
    const auto top = pointOf(top_);
    if (const qint64 row = top ? qint64(top->y) : 0; row != shownRow(terminal_))
        scrollTo(row);
    GhosttySelection selected{};
    const bool selectionLost = selection_ != MarkSelection::None
        && (!pointOf(anchor_) || ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selected) != GHOSTTY_SUCCESS);
    if (selectionLost || !pointOf(mark_)
        || screen_ != get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN))
        return begin();
    readSize();
    apply(); // A line may wrap elsewhere now.
}

void Marking::remember()
{
    if (const auto place = pointOf(mark_); place && !before_)
        track(before_, terminal_, pointAt(place->x, place->y));
}

void Marking::goBack()
{
    if (const auto place = pointOf(before_)) {
        moveTo(place->x, place->y);
        show(place->y);
    }
}

void Marking::put(const Place& place)
{
    track(mark_, terminal_, pointAt(place.column, place.row));
}

void Marking::show(qint64 row)
{
    const qint64 top = shownRow(terminal_);
    if (row < top)
        scrollTo(row);
    else if (row >= top + rows_)
        scrollTo(row - rows_ + 1);
}

void Marking::scrollTo(qint64 firstRow)
{
    GhosttyTerminalScrollViewport request{};
    request.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW;
    request.value.row = size_t(std::max<qint64>(firstRow, 0));
    ghostty_terminal_scroll_viewport(terminal_, request);
}

void Marking::apply()
{
    if (selection_ == MarkSelection::None) {
        ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, nullptr);
        return;
    }
    const auto mark = pointOf(mark_), anchor = pointOf(anchor_);
    Q_ASSERT(mark && anchor);
    Place first{mark->y, mark->x}, last{anchor->y, anchor->x};
    if (last < first)
        std::swap(first, last);
    if (selection_ == MarkSelection::Lines) {
        first = {firstRowOfLine(first.row), 0};
        last = {lastRowOfLine(last.row), columns_ - 1};
    } else {
        // With the second half of a wide character.
        Place& right = selection_ == MarkSelection::Block && first.column > last.column ? first : last;
        if (right.column + 1 < columns_ && kind({right.row, right.column + 1}) == Kind::Filler)
            ++right.column;
    }
    const GhosttySelection selection{cellAt(terminal_, first.column, first.row), cellAt(terminal_, last.column, last.row),
                                     selection_ == MarkSelection::Block};
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &selection);
}

} // namespace terminal_core::detail
