// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <window_system/tab_strip_limits.hpp>

namespace window_system {

// Left and right make a vertical tab strip beside the content.
enum class TabBarPlacement { Top, Bottom, Left, Right };
// Of the rows that only show when they are asked for.
enum class TabRowExpansion { Push, Overlay };
// Which ways of closing leave a sticky tab open, as VS Code's
// workbench.editor.preventPinnedEditorClose: the close-tab shortcut, a
// middle click, both or neither.
enum class StickyTabCloseGuard { KeyboardAndMouse, Keyboard, Mouse, Never };

// As wide as the tabs of a window of macOS get at least, and the range that
// the settings allow for this and for tabs that are pinned.
inline constexpr int minimumTabWidthLimit = 40;
inline constexpr int maximumTabWidthLimit = 400;
inline constexpr int defaultMinimumTabWidth = 120;
inline constexpr int defaultMaximumStickyTabWidth = 200;

inline constexpr int minimumTabTitleWidth = 0;
inline constexpr int maximumTabTitleWidth = 1000000;
inline constexpr int defaultTabTitleWidth = 160;

// Every state is explicit. Hosts need not derive text or icon colors from a
// background.
struct TabVisualColors {
    QColor background;
    QColor text;
    QColor line;
    QColor icon;
    bool operator==(const TabVisualColors&) const = default;
};

struct TabColorPreset {
    QString id;
    QString name;
    TabVisualColors groupActive;
    TabVisualColors groupInactive;
    bool operator==(const TabColorPreset&) const = default;
};

[[nodiscard]] QVector<TabColorPreset> defaultTabColorPresets();
// Translate only untouched built-in labels. Host/user preset names are content.
[[nodiscard]] QString tabColorDisplayName(const TabColorPreset& preset);

struct TabAppearance {
    TabBarPlacement centralPlacement = TabBarPlacement::Top;
    TabBarPlacement pinnedPlacement = TabBarPlacement::Top;
    // The only tab bar of a window, at the top or the bottom, lies in a row
    // with the toolbars as long as there is room.
    bool joinToolbars = true;
    bool multiline = false;
    bool showAllRows = true;
    TabRowExpansion rowExpansion = TabRowExpansion::Overlay;
    bool wheelExpandRows = false;
    // Tabs share their bar evenly. When it gets too narrow for that, they
    // are this wide and scroll.
    int minimumTabWidth = defaultMinimumTabWidth;
    int verticalTabWidth = defaultVerticalTabWidth;
    bool showIcons = true;
    bool showNewTabButton = true;
    bool showNumbers = false;
    // Show named groups' names in their strips.
    bool showGroupNames = true;
    bool showSidebarIcons = false;
    bool showSidebarNumbers = false;
    // Of the panels that are put away. Limits the displayed text in Qt logical
    // pixels, never the stored title or the space of icons and numbers.
    bool clipSidebarTitles = false;
    int maximumSidebarTitleWidth = defaultTabTitleWidth;
    // Sticky tabs stay in view while the others scroll, as wide as their
    // titles up to this.
    int maximumStickyTabWidth = defaultMaximumStickyTabWidth;
    // Sticky tabs take a row of their own above the other tabs, as VS Code's
    // workbench.editor.pinnedTabsOnSeparateRow.
    bool stickyTabsOnSeparateRow = false;
    StickyTabCloseGuard preventStickyClose = StickyTabCloseGuard::KeyboardAndMouse;
    QVector<TabColorPreset> colors = defaultTabColorPresets();
    bool operator==(const TabAppearance&) const = default;
};

} // namespace window_system
