// SPDX-License-Identifier: MIT
#include "window_system/theme.hpp"
#include <window_system/interface_appearance.hpp>

#include <QGuiApplication>
#include <QFontMetrics>

#include <algorithm>

namespace window_system {

Theme scaledInterfaceTheme(const Theme& theme)
{
    auto resolved = theme;
    auto& m = resolved.metrics;
    for (auto* value : {&m.controlHeight, &m.headerHeight, &m.tabHeight, &m.statusHeight,
         &m.edgeThickness, &m.paneHeaderHeight, &m.splitterWidth, &m.cornerRadius,
         &m.padding, &m.spacing, &m.iconSize, &m.groupSplitterWidth}) *value = uiPixels(*value);
    // Font size is independent of interface zoom. Rails must fit the current
    // interface font, and their geometry must agree with the dock surface's insets.
    if (qGuiApp) m.edgeThickness = std::max(m.edgeThickness, QFontMetrics(QGuiApplication::font()).height() + uiPixels(4));
    return resolved;
}

} // namespace window_system
