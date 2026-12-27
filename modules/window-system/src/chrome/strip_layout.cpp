// SPDX-License-Identifier: MIT
#include "strip_layout.hpp"

#include <algorithm>
#include <cstdlib>

namespace window_system {
namespace {

struct Strip {
    const StripSize& size;
    int width = 0;
    bool grows = false;
};

int leastWidth(const StripSize& size) { return size.steps.isEmpty() ? size.minimum : size.steps.first(); }

// Blanks are the gaps themselves. One at the end that only takes what is left
// gets nothing before all others do, and then needs none before it.
int gaps(std::span<const StripWish> strips, int gap)
{
    const auto count = std::ranges::count_if(strips, [](const auto& strip) { return !strip.size.blank; });
    const bool atEnd = !strips.empty() && strips.back().size.blank && strips.back().width > 0;
    return std::max(0, int(count) - (atEnd ? 0 : 1)) * gap;
}

int widthOf(const StripWish& strip)
{
    const auto& size = strip.size;
    if (strip.width < 0) return size.blank ? 0 : size.natural;
    if (size.steps.isEmpty()) return std::max(size.minimum, strip.width);
    return *std::ranges::min_element(size.steps, {}, [&](int step) { return std::abs(step - strip.width); });
}

// Returns what is left of the room, as whole buttons may take more of it away
// than needed.
int shrink(QVector<Strip>& row, int over)
{
    for (auto& strip : row) {
        if (!strip.size.steps.isEmpty()) continue;
        const int less = std::min(over, strip.width - strip.size.minimum);
        strip.width -= less;
        over -= less;
    }
    QVector<Strip*> stepped;
    for (auto& strip : row)
        if (!strip.size.steps.isEmpty()) stepped.append(&strip);
    std::ranges::stable_sort(stepped, {}, [](const Strip* strip) { return strip->size.keep; });
    for (auto* strip : stepped) {
        const auto& steps = strip->size.steps;
        for (auto step = std::ranges::lower_bound(steps, strip->width); over > 0 && step != steps.begin();) {
            --step;
            over -= strip->width - *step;
            strip->width = *step;
        }
    }
    return std::max(0, -over);
}

// Gives what is left to these in equal parts, to each as much as it can take,
// and returns the rest.
int share(const QVector<Strip*>& strips, int left)
{
    auto open = strips;
    while (left > 0 && !open.isEmpty()) {
        const int part = std::max(1, left / int(open.size()));
        for (auto* strip : std::as_const(open)) {
            const int most = strip->size.stretch == StripSize::Stretch::First ? strip->size.maximum - strip->width : left;
            const int more = std::clamp(std::min(part, left), 0, std::max(0, most));
            strip->width += more;
            left -= more;
        }
        open.removeIf([](const Strip* strip) {
            return strip->size.stretch == StripSize::Stretch::First && strip->width >= strip->size.maximum;
        });
    }
    return left;
}

void grow(QVector<Strip>& row, int left)
{
    for (const auto stretch : {StripSize::Stretch::First, StripSize::Stretch::All, StripSize::Stretch::None}) {
        QVector<Strip*> strips;
        for (auto& strip : row)
            if (strip.grows && strip.size.stretch == stretch) strips.append(&strip);
        left = share(strips, left);
    }
}

} // namespace

QVector<StripPlace> layoutStripRow(std::span<const StripWish> strips, int begin, int end, int window, int gap)
{
    const bool filled = std::ranges::any_of(strips, [](const auto& strip) {
        return strip.size.stretch == StripSize::Stretch::All && strip.width < 0; });
    QVector<Strip> row;
    int left = end - begin - gaps(strips, gap);
    for (const auto& strip : strips) {
        const bool grows = strip.width < 0 && (strip.size.blank ? !filled : strip.size.stretch != StripSize::Stretch::None);
        row.append({strip.size, widthOf(strip), grows});
        left -= row.last().width;
    }
    grow(row, left < 0 ? shrink(row, -left) : left);

    const auto advance = [&](const Strip& strip) { return strip.width + (strip.size.blank ? 0 : gap); };
    QVector<int> blanks;
    for (int index = 0; index < row.size(); ++index)
        if (row.at(index).size.blank && row.at(index).grows) blanks.append(index);
    if (blanks.size() == 2) {
        auto& before = row[blanks.first()];
        auto& after = row[blanks.last()];
        int x = begin, inner = 0;
        for (int index = 0; index < blanks.first(); ++index) x += advance(row.at(index));
        for (int index = blanks.first() + 1; index < blanks.last(); ++index) inner += advance(row.at(index));
        const int both = before.width + after.width;
        before.width = std::clamp((window - inner + gap) / 2 - x, 0, both);
        after.width = both - before.width;
    }

    QVector<StripPlace> places;
    int x = begin;
    for (const auto& strip : row) {
        // The last one ends where the row does.
        places.append({x, strip.size.blank ? std::clamp(end - x, 0, strip.width) : strip.width});
        x += advance(strip);
    }
    return places;
}

int minimumRowWidth(std::span<const StripWish> strips, int gap)
{
    int width = gaps(strips, gap);
    for (const auto& strip : strips) width += leastWidth(strip.size);
    return width;
}

} // namespace window_system
