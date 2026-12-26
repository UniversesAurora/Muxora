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
Line shareLine(double left, double right, int count, double least, double greatest, double gap, std::span<const double> widths = {})
{
    const double room = std::max(0.0, right - left);
    double taken = 0;
    int shared = count;
    for (const double width : widths) {
        taken += width > 0 ? width + gap : 0;
        shared -= width > 0;
    }
    const double share = (room + gap - taken) / std::max(1, shared) - gap;
    const double width = std::max(0.0, std::max(std::min(least, room), std::min(share, greatest)));
    Line line{left, right, 0, {0}};
    for (int i = 0; i < count; ++i)
        line.edges.push_back(line.edges.back() + (!widths.empty() && widths[i] > 0 ? widths[i] : width) + gap);
    line.range = std::max(0.0, line.edges.back() - gap - room);
    return line;
}

// The tabs from `first` on in a line that may be longer than its room.
void fillLine(TabLayout& layout, const Line& line, double top, double height, double gap, double scroll, double unit, int first,
              int current, int number)
{
    const int count = int(line.edges.size()) - 1;
    const double start = line.left - gap / 2 - std::clamp(scroll, 0.0, line.range);
    const double low = line.left - gap / 2;
    const auto edge = [&](int i) { return start + line.edges[i]; };
    const double usual = line.edges.back() / std::max(1, count);
    const double sliver = kLeastSliver * unit;
    const double high = line.range > 0 ? line.right + gap / 2 : edge(count);
    const auto put = [&](int i, double from, double to) {
        layout.places[first + i] = {QRectF(std::min(from + gap / 2, line.right), top, std::max(0.0, to - from - gap), height), number, false};
    };
    const auto fill = [&](int from, int to, double lowest, double highest) {
        const Squeeze squeeze(lowest, highest, edge(from), edge(to), usual, sliver);
        for (int i = from; i < to; ++i)
            put(i, squeeze(edge(i)), squeeze(edge(i + 1)));
    };
    const int chosen = current - first;
    if (line.range <= 0 || chosen < 0 || chosen >= count) {
        fill(0, count, low, high);
        return;
    }
    // The current one is whole. The others share what is left at its sides.
    const double pitch = edge(chosen + 1) - edge(chosen);
    const Squeeze squeeze(low, high, edge(0), edge(count), usual, sliver);
    const double whole = std::min(edge(chosen), squeeze(edge(chosen + 1)) - pitch);
    const double pushed = squeeze(edge(chosen)); // to the right, at the left end
    const double place = std::clamp(pushed > edge(chosen) ? pushed : whole, low, std::max(low, high - pitch));
    fill(0, chosen, low, place);
    put(chosen, place, place + pitch);
    fill(chosen + 1, count, place + pitch, high);
}

void arrangeLines(const TabBarShape& shape, TabLayout& layout, int count, int pinned, int current, std::span<const double> widths)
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
        Line line = shareLine(start, right, count - first, least, 1e9, gap, widths.empty() ? widths : widths.subspan(first));
        fillLine(layout, line, top + inset, tabHeight, gap, shape.scroll, unit, first, current, number);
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

void arrangeColumn(const TabBarShape& shape, TabLayout& layout, int count, int pinned)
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
    layout.height = shape.height;
}

} // namespace

TabLayout arrangeTabs(const TabBarShape& shape, int count, int pinned, int current, std::span<const double> widths)
{
    Q_ASSERT(pinned >= 0 && pinned <= count && (widths.empty() || int(widths.size()) == count));
    TabLayout layout;
    layout.places.resize(count);
    double inset = kInset;
    if (shape.arrangement == TabArrangement::Column) {
        arrangeColumn(shape, layout, count, pinned);
        inset = kColumnInset;
    } else {
        arrangeLines(shape, layout, count, pinned, current, widths);
    }
    inset *= shape.unit;
    layout.area = QRectF(0, 0, shape.width, layout.height).adjusted(inset, inset, -inset, -inset);
    return layout;
}

double scrollToTab(const TabBarShape& shape, const TabLayout& layout, int pinned, int tab)
{
    const bool apart = shape.pinnedApart && shape.arrangement != TabArrangement::Column;
    if (tab < 0 || tab >= layout.count() || (tab < pinned && !apart && shape.arrangement != TabArrangement::Rows))
        return shape.scroll;
    if (shape.arrangement != TabArrangement::Row && !(apart && tab < pinned)) {
        const QRectF rect = layout.places[tab].rect;
        const double inset = kInset * shape.unit;
        const double above = layout.view.top() + inset - rect.top();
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
    const double most = tab == first ? 0 : start - margin;
    return std::clamp(std::clamp(scroll, std::min(least, most), std::max(least, most)), 0.0, range);
}

} // namespace glass_ui
