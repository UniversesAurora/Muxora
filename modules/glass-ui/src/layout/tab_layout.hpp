// SPDX-License-Identifier: MIT
#pragma once

#include <QRectF>

#include <span>
#include <vector>

namespace glass_ui {

enum class TabArrangement {
    Row,   // one line, which scrolls when the tabs would get too narrow
    Rows,  // goes on in the next line instead
    Column // at a side: the pinned ones as tiles, the others below each other
};

// All that the places of tabs depend on. Lengths are logical pixels, those
// that the program does not choose follow from `unit`.
struct TabBarShape {
    TabArrangement arrangement = TabArrangement::Row;
    bool pinnedApart = false; // not in a column: the pinned ones have a line of their own above
    bool stacked = false;     // in a column: the pinned ones below each other, not as tiles
    bool slim = false;        // a column with room for the symbols only
    // In a capsule of their own: right beside each other in a line, each as
    // wide as it asks for, or with less room down to its symbol. In a column
    // the symbols lie below each other. None is pinned then.
    bool snug = false;
    double width = 0;
    double height = 0;        // of a column, or the most that rows may take; 0 is no limit
    double unit = 1;
    double leastWidth = 120;
    double greatestPinnedWidth = 200; // of pinned ones apart, which do not fill the line
    double scroll = 0;        // of the tabs that are not pinned
    double pinnedScroll = 0;  // of those that are, where they are apart
};

struct TabTraits {
    double width = 0; // that it keeps in a line that scrolls, or asks for where they are snug, or 0
    int head = -1;    // which of the tabs is the head of the folder that it is in, itself for that one
};

struct TabPlace {
    QRectF rect;
    int line = 0;         // counted from the top, over both parts
    bool compact = false; // has only room for the symbol
    bool stuck = false;   // the head of a folder, kept at the end that its tabs have scrolled out at
};

struct TabLayout {
    std::vector<TabPlace> places;
    // What the tabs lie in; empty where there is none.
    QRectF pinnedTrough;
    QRectF openTrough;
    // The part that the tabs scroll in, where they leave it at the ends
    // instead of being pressed together.
    QRectF view;
    QRectF area;       // where a tab can be dragged
    QRectF pinnedLine; // between the pinned and the other tabs, if anything is
    double height = 0;
    double needed = 0; // the width at which all tabs but those apart fit into one line, or a snug column every one
    double range = 0;  // how far the two parts can be scrolled
    double pinnedRange = 0;
    // Where the tabs of a scrolling line begin and the last one ends, before
    // anything is pressed together: of the pinned ones apart and the others.
    std::vector<double> pinnedEdges;
    std::vector<double> edges;

    int count() const { return int(places.size()); }
};

// The first `pinned` of `count` tabs are the pinned ones. The `current` one is
// never covered at the ends of a line; -1 is none. The head of a folder stays
// in sight as long as any of its tabs. `traits` has those of every tab, or of
// none.
TabLayout arrangeTabs(const TabBarShape& shape, int count, int pinned, int current, std::span<const TabTraits> traits = {});

// The scroll position nearest to the one in `shape` that shows a whole tab.
double scrollToTab(const TabBarShape& shape, const TabLayout& layout, int pinned, int tab, std::span<const TabTraits> traits = {});

} // namespace glass_ui
