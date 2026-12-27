// SPDX-License-Identifier: MIT
#include "tab_layout.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {

namespace {

// Lengths of the tab bars of macOS 27: of NSTabBar for the lines, and of the
// one at the side of Safari for the column.
constexpr double kInset = 2; // between the trough and its tabs
constexpr double kGap = 1;
constexpr double kTabHeight = 24;
constexpr double kLineGap = 2;
constexpr double kPartGap = 6; // between two troughs
constexpr double kPinnedWidth = 36;
constexpr double kPinnedLineRoom = 5;
constexpr double kPinnedLineHeight = 16;
constexpr double kColumnInset = 8;
constexpr double kColumnTabHeight = 36;
constexpr double kColumnLineRoom = 17;
constexpr double kTileGap = 4;
constexpr double kLeastTile = 44;
constexpr double kLeastSliver = 8;
constexpr double kSnugSize = 32; // along the capsule
constexpr double kSnugHeight = 28; // of a line

// Presses the part of a line beyond [low, high] into its ends, the further
// away the more. `first` and `last`, the ends of the line, go to the ends of
// the view. In NSTabBar the edges of all tabs stay in sight there, closer and
// closer; here an end never takes more than one `pitch`, the width of a tab,
// and what would be a mere sliver there goes under the one before. So about
// three edges are seen however many tabs there are.
class Squeeze {
public:
    Squeeze(double low, double high, double first, double last, double pitch, double sliver)
        : low_(low), high_(std::max(low, high)), pitch_(pitch), sliver_(sliver), before_(depth(low - first)), after_(depth(last - high))
    {
    }
    double operator()(double x) const
    {
        if (after_ > 0 && x > high_ - after_)
            x = high_ - clear(after_ - pressed(x - high_ + after_));
        if (before_ > 0 && x < low_ + before_)
            x = low_ + clear(before_ - pressed(low_ + before_ - x));
        return std::clamp(x, low_, high_);
    }

private:
    double pressed(double x) const { return -pitch_ * std::expm1(-x / pitch_); }
    // How far from the end an edge is, or 0 where it is too close to it.
    double clear(double x) const { return x < 3 * sliver_ ? std::max(0.0, x - sliver_) * 1.5 : x; }
    // How much of the view is needed for `hidden` more than fits into it, so
    // that pressed(depth + hidden) is the depth.
    double depth(double hidden) const
    {
        if (hidden <= 0)
            return 0;
        const double wanted = hidden / pitch_;
        double u = std::min(1.0, std::sqrt(2 * wanted));
        for (int i = 0; i < 8; ++i) {
            const double left = std::exp(-u - wanted);
            u -= (u + left - 1) / (1 - left);
        }
        return pitch_ * u;
    }

    double low_;
    double high_;
    double pitch_;
    double sliver_;
    double before_;
    double after_;
};

struct Line {
    double left = 0;
    double right = 0;
    double range = 0;
    std::vector<double> edges; // of the tabs with half a gap at each side, from 0
};

// Shares a line equally between tabs, none narrower than `least`, but for
// those with a width of their own.
Line shareLine(double left, double right, int count, double least, double greatest, double gap, std::span<const TabTraits> tabs = {})
{
    const double room = std::max(0.0, right - left);
    double taken = 0;
    int shared = count;
    for (const TabTraits& tab : tabs) {
        taken += tab.width > 0 ? tab.width + gap : 0;
        shared -= tab.width > 0;
    }
    const double share = (room + gap - taken) / std::max(1, shared) - gap;
    const double width = std::max(0.0, std::max(std::min(least, room), std::min(share, greatest)));
    Line line{left, right, 0, {0}};
    for (int i = 0; i < count; ++i)
        line.edges.push_back(line.edges.back() + (!tabs.empty() && tabs[i].width > 0 ? tabs[i].width : width) + gap);
    line.range = std::max(0.0, line.edges.back() - gap - room);
    return line;
}

// Where the tabs of a line that scrolls are seen. The head of a folder goes no
// further than to the left end. Its tabs are pressed together behind it there,
// until the first tab after the folder gets to the head and pushes it away.
class LineFiller {
public:
    struct Extent {
        double from = 0;
        double to = 0;
    };
    // `tabs` are those from `first` on in the traits of all.
    LineFiller(const Line& line, double start, double sliver, std::span<const TabTraits> tabs, int first, int chosen)
        : line_(line), start_(start), sliver_(sliver), tabs_(tabs), first_(first), chosen_(chosen), extents_(line.edges.size() - 1)
    {
        usual_ = line.edges.back() / double(std::max<size_t>(1, extents_.size()));
        double widest = 0;
        for (int i = 0; i < int(tabs_.size()); ++i)
            widest = std::max(widest, isHead(i) ? width(i) : 0);
        // Otherwise little more than the head would be left.
        sticks_ = widest > 0 && line.right - line.left > widest + 2 * usual_;
    }

    double edge(int i) const { return start_ + line_.edges[i]; }
    double width(int i) const { return line_.edges[i + 1] - line_.edges[i]; }
    const Extent& operator[](int i) const { return extents_[i]; }

    void fillAll(double low, double high)
    {
        const int count = int(extents_.size());
        fill(0, count, low, high);
        if (chosen_ < 0 || line_.range <= 0)
            return;
        // The current one is whole, and the head of its folder in front of it.
        // The others share what is left at their sides and between them.
        const int head = !sticks_ || tabs_[chosen_].head < 0 ? chosen_ : tabs_[chosen_].head - first_;
        const double pitch = width(chosen_);
        const auto [from, to] = extents_[chosen_];
        const double wanted = from > edge(chosen_) ? from : std::min(edge(chosen_), to - pitch);
        const double place = std::clamp(wanted, low, std::max(low, high - pitch));
        const double front = head == chosen_ ? place : std::max(low, std::min(edge(head), place - width(head)));
        fill(0, head, low, front);
        if (head != chosen_) {
            put(head, front, std::min(front + width(head), place));
            press(head + 1, chosen_, extents_[head].to, place, edge(head + 1));
        }
        put(chosen_, place, place + pitch);
        fill(chosen_ + 1, count, place + pitch, high);
    }

private:
    void put(int i, double from, double to) { extents_[i] = {from, to}; }
    // Presses the tabs from `a` to before `b` into [low, high].
    void fill(int a, int b, double low, double high)
    {
        int head = -1;
        const auto hasCurrent = [&] { return head >= 0 && chosen_ > head && chosen_ < endOf(head); };
        for (int i = a; sticks_ && i < b && edge(i) < low + usual_ && !hasCurrent(); ++i)
            head = isHead(i) ? i : head;
        if (head < 0) {
            press(a, b, low, high, edge(a));
            return;
        }
        const int end = endOf(head);
        // The folder of the current tab stays as long as that does.
        const bool ends = end <= b && !hasCurrent();
        const double wide = width(head);
        if (ends && edge(end) - wide < low) {
            // Pushed away: right before the first tab after the folder.
            const Squeeze squeeze(low, high, edge(end) - wide, edge(b), usual_, sliver_);
            for (int i = a; i < head; ++i)
                put(i, low, low);
            const double after = squeeze(edge(end));
            put(head, low, after);
            for (int i = head + 1; i < end; ++i)
                put(i, after, after);
            for (int i = end; i < b; ++i)
                put(i, squeeze(edge(i)), squeeze(edge(i + 1)));
            return;
        }
        const double from = std::max(low, edge(head));
        const double to = std::min(from + wide, high);
        fill(a, head, low, from);
        put(head, from, to);
        if (ends && edge(end) < low + wide + usual_) {
            // What comes after the folder covers its tabs.
            press(head + 1, end, to, edge(end), edge(head + 1));
            press(end, b, edge(end), high, edge(end));
        } else {
            press(head + 1, b, to, high, edge(head + 1));
        }
    }

    // Of a folder that shows any tabs.
    bool isHead(int i) const { return i + 1 < int(tabs_.size()) && tabs_[i].head == first_ + i && tabs_[i + 1].head == first_ + i; }
    int endOf(int head) const
    {
        int end = head + 1;
        while (end < int(tabs_.size()) && tabs_[end].head == first_ + head)
            ++end;
        return end;
    }
    void press(int a, int b, double low, double high, double first)
    {
        const Squeeze squeeze(low, high, first, edge(b), usual_, sliver_);
        for (int i = a; i < b; ++i)
            put(i, squeeze(edge(i)), squeeze(edge(i + 1)));
    }

    const Line& line_;
    double start_;
    double sliver_;
    std::span<const TabTraits> tabs_;
    int first_;
    int chosen_;
    std::vector<Extent> extents_;
    double usual_;
    bool sticks_;
};

// The tabs from `first` on in a line that may be longer than its room.
void fillLine(TabLayout& layout, const Line& line, double top, double height, double gap, double scroll, double unit, int first,
              int current, int number, std::span<const TabTraits> tabs = {})
{
    const int count = int(line.edges.size()) - 1;
    const double low = line.left - gap / 2;
    const double start = low - std::clamp(scroll, 0.0, line.range);
    const int chosen = current - first < count ? current - first : -1;
    LineFiller filler(line, start, kLeastSliver * unit, tabs, first, chosen);
    const double high = line.range > 0 ? line.right + gap / 2 : filler.edge(count);
    filler.fillAll(low, high);
    double open = -1; // where one began that is too narrow to be seen
    for (int i = 0; i < count; ++i) {
        auto [from, to] = filler[i];
        if (open >= 0 && i != chosen)
            from = open;
        const bool seen = to - from > gap + unit;
        open = seen ? -1 : from;
        layout.places[first + i] = {QRectF(std::min(from + gap / 2, line.right), top, seen ? to - from - gap : 0, height), number, false,
                                    !tabs.empty() && tabs[i].head == first + i && from > filler.edge(i) + gap};
    }
}

double neededWidth(const TabBarShape& shape, int count, int pinned, std::span<const TabTraits> traits)
{
    const double gap = kGap * shape.unit;
    double width = 2 * kInset * shape.unit;
    if (shape.arrangement == TabArrangement::Rows) {
        const int cells = shape.pinnedApart ? count - pinned : count;
        return width + cells * (shape.leastWidth + gap) - (cells > 0 ? gap : 0);
    }
    if (pinned > 0 && !shape.pinnedApart)
        width += pinned * (kPinnedWidth * shape.unit + gap) + (pinned < count ? kPinnedLineRoom * shape.unit : 0) - gap;
    for (int i = pinned; i < count; ++i)
        width += (!traits.empty() && traits[i].width > 0 ? traits[i].width : shape.leastWidth) + (i > pinned ? gap : 0);
    return width;
}

void arrangeLines(const TabBarShape& shape, TabLayout& layout, int count, int pinned, int current, std::span<const TabTraits> traits)
{
    const double unit = shape.unit;
    const double inset = kInset * unit;
    const double gap = kGap * unit;
    const double tabHeight = kTabHeight * unit;
    const double left = inset;
    const double right = shape.width - inset;
    const double least = shape.leastWidth;
    double top = 0;
    int number = 0;
    int first = 0;

    if (shape.pinnedApart && pinned > 0) {
        Line line = shareLine(left, right, pinned, least, std::max(least, shape.greatestPinnedWidth), gap);
        fillLine(layout, line, inset, tabHeight, gap, shape.pinnedScroll, unit, 0, current, number++);
        const double end = line.range > 0 ? right : left + line.edges.back() - gap;
        layout.pinnedEdges = std::move(line.edges);
        layout.pinnedTrough = QRectF(0, 0, end + inset, tabHeight + 2 * inset);
        layout.pinnedRange = line.range;
        layout.height = layout.pinnedTrough.height();
        if (pinned == count)
            return;
        top = layout.pinnedTrough.bottom() + kPartGap * unit;
        first = pinned;
    }

    if (shape.arrangement == TabArrangement::Row) {
        double start = left;
        if (first < pinned) {
            // Only symbols, which stay while the others scroll.
            const double width = std::min(kPinnedWidth * unit, std::max(0.0, (right - left) * 0.6 / pinned - gap));
            for (int i = 0; i < pinned; ++i)
                layout.places[i] = {QRectF(start + i * (width + gap), top + inset, width, tabHeight), number, true};
            start += pinned * (width + gap);
            if (pinned < count) {
                const double height = kPinnedLineHeight * unit;
                const double room = kPinnedLineRoom * unit;
                layout.pinnedLine = QRectF(start + (room - gap - unit) / 2, top + inset + (tabHeight - height) / 2, unit, height);
                start += room - gap;
            }
            first = pinned;
        }
        const auto tabs = traits.empty() ? traits : traits.subspan(first);
        Line line = shareLine(start, right, count - first, least, 1e9, gap, tabs);
        fillLine(layout, line, top + inset, tabHeight, gap, shape.scroll, unit, first, current, number, tabs);
        layout.range = line.range;
        layout.edges = std::move(line.edges);
        layout.openTrough = QRectF(0, top, shape.width, tabHeight + 2 * inset);
    } else {
        const int tabs = count - first;
        const int fit = std::max(1, int((right - left + gap) / (least + gap)));
        const int columns = std::min(std::max(1, tabs), fit);
        const double width = std::max(0.0, (right - left + gap) / columns - gap);
        const double pitch = tabHeight + kLineGap * unit;
        const int lines = std::max(1, (tabs + columns - 1) / columns);
        const double whole = lines * pitch - kLineGap * unit + 2 * inset;
        // Full lines only, and at least one.
        double height = whole;
        if (shape.height > 0 && top + whole > shape.height)
            height = std::max(1.0, std::floor((shape.height - top - 2 * inset + kLineGap * unit) / pitch)) * pitch - kLineGap * unit + 2 * inset;
        layout.range = std::max(0.0, whole - height);
        const double scroll = std::clamp(shape.scroll, 0.0, layout.range);
        for (int i = 0; i < tabs; ++i)
            layout.places[first + i] = {QRectF(left + i % columns * (width + gap), top + inset + i / columns * pitch - scroll, width, tabHeight),
                                        number + i / columns, false};
        layout.openTrough = QRectF(0, top, shape.width, height);
    }
    layout.view = layout.openTrough;
    layout.height = layout.openTrough.bottom();
}

void arrangeColumn(const TabBarShape& shape, TabLayout& layout, int count, int pinned, std::span<const TabTraits> traits)
{
    const double unit = shape.unit;
    const double inset = kColumnInset * unit;
    const double tabHeight = kColumnTabHeight * unit;
    const double room = std::max(0.0, shape.width - 2 * inset);
    double top = inset;
    int number = 0;
    if (pinned > 0) {
        const double gap = kTileGap * unit;
        const int fit = std::max(1, int((room + gap) / (kLeastTile * unit + gap)));
        const int columns = shape.stacked ? 1 : std::min(pinned, fit);
        const double width = std::max(0.0, (room + gap) / columns - gap);
        for (int i = 0; i < pinned; ++i)
            layout.places[i] = {QRectF(inset + i % columns * (width + gap), top + i / columns * (tabHeight + gap), width, tabHeight),
                                i / columns, columns > 2 || shape.slim};
        number = (pinned + columns - 1) / columns;
        top += number * (tabHeight + gap) - gap;
        if (pinned < count) {
            const double line = kColumnLineRoom * unit;
            layout.pinnedLine = QRectF(inset, top + (line - unit) / 2, room, unit);
            top += line;
        }
    }
    const int tabs = count - pinned;
    const double pitch = tabHeight + kGap * unit;
    const double whole = tabs * pitch;
    layout.view = QRectF(0, top, shape.width, std::max(0.0, shape.height - top));
    layout.range = std::max(0.0, whole - layout.view.height());
    const double scroll = std::clamp(shape.scroll, 0.0, layout.range);
    for (int i = 0; i < tabs; ++i)
        layout.places[pinned + i] = {QRectF(inset, top + i * pitch - scroll, room, tabHeight), number + i, shape.slim};
    // The head of the folder at the top stays there until its last tab is gone.
    if (const int upper = pinned + int(scroll / pitch); scroll > 0 && upper < count && !traits.empty() && traits[upper].head >= 0) {
        const int head = traits[upper].head;
        int last = upper;
        while (last + 1 < count && traits[last + 1].head == head)
            ++last;
        TabPlace& place = layout.places[head];
        place.stuck = last > head && place.rect.top() < top;
        if (place.stuck)
            place.rect.moveTop(std::min(top, layout.places[last].rect.top()));
    }
    layout.height = shape.height;
}

void arrangeSnug(const TabBarShape& shape, TabLayout& layout, int count, std::span<const TabTraits> traits)
{
    const bool column = shape.arrangement == TabArrangement::Column;
    const double slim = kSnugSize * shape.unit;
    const double room = column ? shape.height : shape.width;
    for (const TabTraits& tab : traits)
        layout.needed = column ? std::max(layout.needed, tab.width) : layout.needed + tab.width;
    const double shown = column || layout.needed <= count * slim ? 0 : std::clamp((room - count * slim) / (layout.needed - count * slim), 0.0, 1.0);
    layout.height = column ? shape.height : kSnugHeight * shape.unit;
    layout.view = QRectF(0, 0, shape.width, layout.height);
    const double whole = count * slim + shown * (layout.needed - count * slim);
    layout.range = std::max(0.0, whole - room);
    double at = -std::clamp(shape.scroll, 0.0, layout.range);
    for (int i = 0; i < count; ++i) {
        const double length = shown > 0 ? slim + shown * (traits[i].width - slim) : slim;
        layout.places[i].rect = column ? QRectF(0, at, shape.width, length) : QRectF(at, 0, length, layout.height);
        at += length;
    }
}

} // namespace

TabLayout arrangeTabs(const TabBarShape& shape, int count, int pinned, int current, std::span<const TabTraits> traits)
{
    Q_ASSERT(pinned >= 0 && pinned <= count && (traits.empty() || int(traits.size()) == count));
    TabLayout layout;
    layout.places.resize(count);
    if (shape.snug) {
        arrangeSnug(shape, layout, count, traits);
        layout.area = layout.view;
        return layout;
    }
    double inset = kInset;
    if (shape.arrangement == TabArrangement::Column) {
        arrangeColumn(shape, layout, count, pinned, traits);
        inset = kColumnInset;
    } else {
        arrangeLines(shape, layout, count, pinned, current, traits);
        layout.needed = neededWidth(shape, count, pinned, traits);
    }
    inset *= shape.unit;
    layout.area = QRectF(0, 0, shape.width, layout.height).adjusted(inset, inset, -inset, -inset);
    return layout;
}

double scrollToTab(const TabBarShape& shape, const TabLayout& layout, int pinned, int tab, std::span<const TabTraits> traits)
{
    const bool apart = shape.pinnedApart && shape.arrangement != TabArrangement::Column;
    if (tab < 0 || tab >= layout.count() || (tab < pinned && !apart && shape.arrangement != TabArrangement::Rows))
        return shape.scroll;
    if (shape.snug) {
        const QRectF rect = layout.places[tab].rect;
        const bool column = shape.arrangement == TabArrangement::Column;
        const double before = column ? -rect.top() : -rect.left();
        const double after = column ? rect.bottom() - layout.view.bottom() : rect.right() - layout.view.right();
        return std::clamp(shape.scroll + (before > 0 ? -before : std::max(0.0, after)), 0.0, layout.range);
    }
    // The head of its folder is in front of it at the end.
    const int head = !traits.empty() && traits[tab].head != tab ? traits[tab].head : -1;
    if (shape.arrangement != TabArrangement::Row && !(apart && tab < pinned)) {
        const QRectF rect = layout.places[tab].rect;
        const double inset = kInset * shape.unit;
        const double room = head >= 0 && shape.arrangement == TabArrangement::Column ? (kColumnTabHeight + kGap) * shape.unit : inset;
        const double above = layout.view.top() + room - rect.top();
        const double below = rect.bottom() - layout.view.bottom() + inset;
        return std::clamp(shape.scroll + (above > 0 ? -above : std::max(0.0, below)), 0.0, layout.range);
    }
    // In a line every tab is whole that lies clear of the pressed ends.
    const bool inPinned = tab < pinned;
    const int first = inPinned ? 0 : pinned;
    const int last = (inPinned ? pinned : layout.count()) - 1;
    const double range = inPinned ? layout.pinnedRange : layout.range;
    const double scroll = inPinned ? shape.pinnedScroll : shape.scroll;
    if (range <= 0)
        return 0;
    const std::vector<double>& edges = inPinned ? layout.pinnedEdges : layout.edges;
    const double gap = kGap * shape.unit;
    const double room = edges.back() - gap - range;
    const double start = edges[tab - first];
    const double pitch = edges[tab - first + 1] - start;
    const double margin = std::min(pitch / 2, std::max(0.0, (room - pitch) / 2));
    const double least = tab == last ? range : start + pitch - gap + margin - room;
    const double most = tab == first ? 0 : start - margin - (head >= first ? edges[head - first + 1] - edges[head - first] : 0);
    return std::clamp(std::clamp(scroll, std::min(least, most), std::max(least, most)), 0.0, range);
}

} // namespace glass_ui
