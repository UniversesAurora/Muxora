#include "marking.hpp"

#include "line_reader.hpp"
#include "selection.hpp"

#include <algorithm>

namespace terminal_core::detail {
namespace {

constexpr std::u32string_view wordSeparators = U"'\"\u2502`|:;,()[]{}<>$";

} // namespace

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

void Marking::read(qint64 row)
{
    if (row == readRow_)
        return;
    readRow_ = row;
    kinds_.assign(size_t(columns_), Kind::Blank);
    characters_.assign(size_t(columns_), 0);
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
        characters_[size_t(column)] = char32_t(character);
        if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL)
            kinds_[size_t(column)] = Kind::Half;
        else if (wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
            kinds_[size_t(column)] = Kind::Gap;
        else if (blanks.find(char32_t(character)) == blanks.npos)
            kinds_[size_t(column)] = wordSeparators.find(char32_t(character)) == wordSeparators.npos ? Kind::Word : Kind::Separator;
    }
}

const std::vector<Marking::Kind>& Marking::kinds(qint64 row)
{
    read(row);
    return kinds_;
}

char32_t Marking::character(const Place& place)
{
    read(place.row);
    return characters_[size_t(place.column)];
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
    while (column > 0 && (cells[size_t(column)] == Kind::Blank || cells[size_t(column)] >= Kind::Half))
        --column;
    return column;
}

Marking::Place Marking::snapped(Place place)
{
    place.column = std::min(place.column, columns_ - 1);
    while (place.column > 0 && kind(place) >= Kind::Half)
        --place.column;
    return place;
}

std::optional<Marking::Step> Marking::next(const Place& place)
{
    Place next = place;
    while (++next.column < columns_) {
        if (kind(next) < Kind::Half)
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

Marking::Place Marking::bracket(Place place)
{
    constexpr std::u32string_view brackets = U"()[]{}"; // Each next to its other one.
    const Place start = place;
    size_t found = brackets.find(character(place));
    while (found == brackets.npos) {
        const auto step = next(place);
        if (!step || step->newLine)
            return start;
        place = step->place;
        found = brackets.find(character(place));
    }
    const char32_t same = brackets[found], other = brackets[found ^ 1];
    const bool on = found % 2 == 0;
    int open = 1;
    while (const auto step = on ? next(place) : previous(place)) {
        place = step->place;
        const char32_t here = character(place);
        open += here == same ? 1 : here == other ? -1 : 0;
        if (open == 0)
            return place;
    }
    return start;
}

Marking::Place Marking::paragraph(Place place, bool on)
{
    const qint64 last = on ? lastRow_ : 0;
    const int step = on ? 1 : -1;
    qint64 row = place.row;
    while (row != last && blank(row))
        row += step;
    while (row != last && !blank(row))
        row += step;
    return {row, on && !blank(row) ? lastText(row) : 0};
}

Marking::Place Marking::prompt(Place place, bool on)
{
    for (qint64 row = place.row + (on ? 1 : -1); row >= 0 && row <= lastRow_; row += on ? 1 : -1) {
        const GhosttyGridRef cell = cellAt(terminal_, 0, row);
        GhosttyRow data{};
        GhosttyRowSemanticPrompt prompt = GHOSTTY_ROW_SEMANTIC_NONE;
        ghostty_grid_ref_row(&cell, &data);
        ghostty_row_get(data, GHOSTTY_ROW_DATA_SEMANTIC_PROMPT, &prompt);
        if (prompt == GHOSTTY_ROW_SEMANTIC_PROMPT)
            return {row, firstText(row)};
    }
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
    case MarkMotion::Bracket: return bracket(place);
    case MarkMotion::ParagraphBack: return paragraph(place, false);
    case MarkMotion::ParagraphOn: return paragraph(place, true);
    case MarkMotion::PromptBack: return prompt(place, false);
    case MarkMotion::PromptOn: return prompt(place, true);
    case MarkMotion::ShownTop: return startOf(std::min(shownRow(terminal_), lastRow_));
    case MarkMotion::ShownMiddle: return startOf(std::min(shownRow(terminal_) + (rows_ - 1) / 2, lastRow_));
    case MarkMotion::ShownBottom: return startOf(std::min(shownRow(terminal_) + rows_ - 1, lastRow_));
    case MarkMotion::Top: return startOf(0);
    case MarkMotion::Bottom: return startOf(lastRow_);
    default: break; // scrolled()
    }
    Q_UNREACHABLE_RETURN(place);
}

Marking::Place Marking::moved(Place place, MarkMotion motion, int count)
{
    for (; count > 0; --count) {
        const Place before = std::exchange(place, moved(place, motion));
        if (place == before)
            break;
    }
    return place;
}

std::optional<Marking::Place> Marking::scrolled(Place place, MarkMotion motion, int count)
{
    using enum MarkMotion;
    const qint64 top = shownRow(terminal_);
    switch (motion) {
    case HalfPageUp:
    case HalfPageDown:
    case PageUp:
    case PageDown: {
        // The place stays where it was in what is shown.
        const bool half = motion == HalfPageUp || motion == HalfPageDown;
        const bool up = motion == HalfPageUp || motion == PageUp;
        const qint64 rows = qint64(half ? std::max(rows_ / 2, 1) : rows_) * count * (up ? -1 : 1);
        scrollTo(top + rows);
        return Place{std::clamp(place.row + rows, qint64(0), lastRow_), wantedColumn_};
    }
    case RowUp:
    case RowDown: {
        scrollTo(top + (motion == RowUp ? -count : count));
        const qint64 shown = shownRow(terminal_);
        const qint64 row = std::min(std::clamp(place.row, shown, shown + rows_ - 1), lastRow_);
        return row == place.row ? place : Place{row, wantedColumn_};
    }
    case ToTop: scrollTo(place.row); return place;
    case ToMiddle: scrollTo(place.row - (rows_ - 1) / 2); return place;
    case ToBottom: scrollTo(place.row - rows_ + 1); return place;
    default: return std::nullopt;
    }
}

void Marking::move(MarkMotion motion, int count)
{
    Q_ASSERT(count > 0);
    if (motion == MarkMotion::Bracket)
        count = 1; // It would only go to and fro.
    readSize();
    Place place = placeNow();
    if (const auto moved = scrolled(place, motion, count))
        return go(*moved);
    place = moved(place, motion, count);
    if (motion != MarkMotion::Up && motion != MarkMotion::Down)
        wantedColumn_ = place.column;
    go(place);
}

bool Marking::move(const MarkCharacter& wanted, int count, bool again)
{
    readSize();
    Place place = placeNow();
    const auto step = [&](const Place& from) -> std::optional<Place> {
        const auto step = wanted.forward ? next(from) : previous(from);
        return step && !step->newLine ? std::optional(step->place) : std::nullopt;
    };
    if (wanted.before && again)
        place = step(place).value_or(place);
    Place before = place;
    while (const auto here = step(place)) {
        before = place;
        place = *here;
        if (character(place) != wanted.character || --count > 0)
            continue;
        if (wanted.before)
            place = before;
        wantedColumn_ = place.column;
        go(place);
        return true;
    }
    return false;
}

Marking::Place Marking::placeNow()
{
    const auto place = pointOf(mark_);
    Q_ASSERT(place); // check() sees to it.
    if (place->y <= lastRow_)
        return {place->y, place->x};
    return snapped({lastRow_, place->x}); // The rows below were cleared.
}

void Marking::go(const Place& place)
{
    put(snapped(place));
    show(place.row);
    apply();
}

void Marking::moveTo(int column, qint64 row)
{
    readSize();
    put(snapped({std::min(row, lastRow_), column}));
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

std::optional<std::pair<Marking::Place, Marking::Place>> Marking::wordAt(const Place& place, bool big)
{
    Place first = place, last = place;
    const Kind word = kind(place, big);
    if (word == Kind::Blank)
        return std::nullopt;
    for (auto step = previous(first); step && !step->newLine && kind(step->place, big) == word; step = previous(first))
        first = step->place;
    for (auto step = next(last); step && !step->newLine && kind(step->place, big) == word; step = next(last))
        last = step->place;
    return std::pair(first, last);
}

bool Marking::selectWord(bool big)
{
    readSize();
    const auto word = wordAt(placeNow(), big);
    if (!word)
        return false;
    selectBetween(word->first, word->second, MarkSelection::Characters);
    show(word->second.row);
    return true;
}

QString Marking::goToWord()
{
    readSize();
    const auto word = wordAt(placeNow(), false);
    if (!word)
        return {};
    const auto& [first, last] = *word;
    wantedColumn_ = first.column;
    go(first);
    return textOf(terminal_, {cellAt(terminal_, first.column, first.row), cellAt(terminal_, last.column, last.row), false});
}

bool Marking::selectOver(MarkMotion motion, int count)
{
    using enum MarkMotion;
    if (motion == Bracket)
        count = 1;
    readSize();
    const Place from = placeNow();
    const Place almost = moved(from, motion, count - 1);
    const Place to = snapped(count > 0 ? moved(almost, motion, 1) : almost);
    Place first = std::min(from, to), last = std::max(from, to);
    if (motion == Up || motion == Down || motion == Top || motion == Bottom
        || motion == ShownTop || motion == ShownMiddle || motion == ShownBottom) {
        selectBetween(first, last, MarkSelection::Lines);
        return true;
    }
    if (motion == WordStart || motion == BigWordStart) {
        // As far as the next word, but not over the end of the line, and with
        // all of the last word there is.
        const bool big = motion == BigWordStart;
        auto step = previous(to);
        const bool inWord = to == almost || (!step->newLine && kind(step->place, big) == kind(to, big));
        if (!inWord) {
            last = step->place;
            while (step && !step->newLine && kind(step->place) == Kind::Blank)
                step = previous(step->place);
            if (step && step->newLine) { // It is the first one of its line.
                last = step->place;
                while (last > first && kind(last) == Kind::Blank)
                    last = previous(last)->place;
            }
        }
    } else if (motion == Bracket) {
        if (first == last)
            return false; // There is none.
    } else if (motion != WordEnd && motion != BigWordEnd && motion != LineEnd) {
        if (first == last)
            return false;
        last = previous(last)->place; // The motion ends before the one it goes to.
    }
    selectBetween(first, last, MarkSelection::Characters);
    return true;
}

void Marking::selectBetween(const Place& first, const Place& last, MarkSelection selection)
{
    track(anchor_, terminal_, pointAt(first.column, first.row));
    selection_ = selection;
    wantedColumn_ = last.column;
    put(last);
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

void Marking::put(int column, qint64 row)
{
    selection_ = MarkSelection::None;
    moveTo(column, row);
}

void Marking::takeOver()
{
    readSize();
    GhosttySelection selected{};
    GhosttyPointCoordinate start{}, end{};
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selected);
    ghostty_terminal_point_from_grid_ref(terminal_, &selected.start, GHOSTTY_POINT_TAG_SCREEN, &start);
    ghostty_terminal_point_from_grid_ref(terminal_, &selected.end, GHOSTTY_POINT_TAG_SCREEN, &end);
    selection_ = selected.rectangle ? MarkSelection::Block : MarkSelection::Characters;
    track(anchor_, terminal_, pointAt(start.x, start.y));
    put(snapped({end.y, end.x}));
    wantedColumn_ = end.x;
}

void Marking::hold(bool writes)
{
    track(top_, terminal_, pointAt(0, shownRow(terminal_)));
    textBefore_.reset();
    if (!writes || selection_ == MarkSelection::None)
        return;
    const auto first = pointOf(first_);
    const qint64 changeable = historyRows(terminal_);
    const int column = first->y >= changeable || selection_ == MarkSelection::Block ? first->x : 0;
    track(changeable_, terminal_, pointAt(column, std::max(qint64(first->y), changeable)));
    textBefore_ = changeableText();
}

QString Marking::changeableText()
{
    GhosttySelection selected{};
    const auto first = pointOf(changeable_);
    GhosttyPointCoordinate last{};
    if (!first || ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selected) != GHOSTTY_SUCCESS
        || ghostty_terminal_point_from_grid_ref(terminal_, &selected.end, GHOSTTY_POINT_TAG_SCREEN, &last) != GHOSTTY_SUCCESS || last.y < first->y)
        return {};
    selected.start = cellAt(terminal_, first->x, first->y);
    return textOf(terminal_, selected);
}

void Marking::check()
{
    if (screen_ != get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN))
        return begin(); // Which shows what it showed when it was left.
    const auto top = pointOf(top_);
    if (const qint64 row = top ? qint64(top->y) : 0; row != shownRow(terminal_))
        scrollTo(row);
    GhosttySelection selected{};
    const bool selectionLost = selection_ != MarkSelection::None
        && (!pointOf(anchor_) || !pointOf(first_) || ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION, &selected) != GHOSTTY_SUCCESS
            || (textBefore_ && *textBefore_ != changeableText()));
    if (!pointOf(mark_))
        return begin();
    if (selectionLost)
        selection_ = MarkSelection::None;
    readSize();
    correct(mark_);
    if (selection_ != MarkSelection::None)
        correct(anchor_);
    apply(); // A line may wrap elsewhere now.
}

void Marking::correct(TrackedCell& cell)
{
    const auto now = pointOf(cell);
    Place place{now->y, now->x};
    if (kind(place) == Kind::Gap && place.row < lastRow_)
        place = {place.row + 1, 0};
    else
        place = snapped(place);
    track(cell, terminal_, pointAt(place.column, place.row));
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
        if (right.column + 1 < columns_ && kind({right.row, right.column + 1}) == Kind::Half)
            ++right.column;
    }
    track(first_, terminal_, pointAt(selection_ == MarkSelection::Block ? std::min(first.column, last.column) : first.column, first.row));
    const GhosttySelection selection{cellAt(terminal_, first.column, first.row), cellAt(terminal_, last.column, last.row),
                                     selection_ == MarkSelection::Block};
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION, &selection);
}

} // namespace terminal_core::detail
