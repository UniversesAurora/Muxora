#include "search.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace terminal_core::detail {
namespace {

std::optional<GhosttyPointCoordinate> shownAt(GhosttyTerminal terminal, const GhosttyGridRef& ref)
{
    GhosttyPointCoordinate point{};
    if (ghostty_terminal_point_from_grid_ref(terminal, &ref, GHOSTTY_POINT_TAG_VIEWPORT, &point) != GHOSTTY_SUCCESS)
        return std::nullopt;
    return point;
}

} // namespace

Search::Search(GhosttyTerminal terminal, const QString& text)
    : terminal_(terminal)
    , search_(create<Handle>([terminal](const GhosttyAllocator* allocator, GhosttySearch* out) {
        return ghostty_search_new(allocator, out, terminal);
    }))
{
    const QByteArray utf8 = text.toUtf8();
    const GhosttyString needle{reinterpret_cast<const uint8_t*>(utf8.constData()), size_t(utf8.size())};
    ghostty_search_set(search_.get(), GHOSTTY_SEARCH_OPT_NEEDLE, &needle);
}

bool Search::advance()
{
    ghostty_search_feed(search_.get());
    GhosttySearchStatus status = GHOSTTY_SEARCH_STATUS_COMPLETE;
    do {
        ghostty_search_tick(search_.get(), &status);
    } while (status == GHOSTTY_SEARCH_STATUS_RUNNING);
    return status != GHOSTTY_SEARCH_STATUS_COMPLETE;
}

bool Search::select(bool newer)
{
    return (newer ? ghostty_search_select_prev : ghostty_search_select_next)(search_.get()) == GHOSTTY_SUCCESS;
}

SearchProgress Search::progress() const
{
    size_t found = 0;
    size_t selected = 0;
    GhosttySearchStatus status = GHOSTTY_SEARCH_STATUS_COMPLETE;
    ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &found);
    ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_STATUS, &status);
    const bool any = ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &selected) == GHOSTTY_SUCCESS;
    return {qsizetype(found), any ? qsizetype(selected) : -1, status == GHOSTTY_SEARCH_STATUS_COMPLETE};
}

QHash<int, QList<Match>> Search::shown(const Size& size) const
{
    GhosttySelectionBuffer buffer{};
    ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buffer);
    std::vector<GhosttySelection> found(buffer.len, GhosttySelection{});
    buffer.ptr = found.data();
    buffer.cap = found.size();
    ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buffer);
    GhosttySelection selected{};
    const bool any = ghostty_search_get(search_.get(), GHOSTTY_SEARCH_DATA_SELECTED_MATCH, &selected) == GHOSTTY_SUCCESS;
    const auto selectedEnd = any ? shownAt(terminal_, selected.end) : std::nullopt;

    QHash<int, QList<Match>> result;
    for (const GhosttySelection& match : found) {
        // One that begins above what is shown, or ends below, shows in part.
        const auto start = shownAt(terminal_, match.start);
        const auto end = shownAt(terminal_, match.end);
        if (!end || int(start ? start->y : 0) >= size.rows)
            continue;
        const bool current = selectedEnd && selectedEnd->x == end->x && selectedEnd->y == end->y;
        const int first = start ? int(start->y) : 0;
        for (int row = first; row <= std::min(int(end->y), size.rows - 1); ++row)
            result[row] << Match{start && row == first ? int(start->x) : 0, row == int(end->y) ? int(end->x) : size.columns - 1, current};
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
