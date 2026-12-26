// SPDX-License-Identifier: MIT
#include "window_system/theme.hpp"
#include <window_system/interface_appearance.hpp>

#include <QGuiApplication>
#include <QFontMetrics>

#include <algorithm>

namespace window_system {

Theme withAccent(Theme theme, const QColor& accent)
{
    const bool dark = theme.surface.lightnessF() < 0.5;
    const auto over = [&](double share) {
        const auto mix = [share](float top, float below) { return float(top * share + below * (1 - share)); };
        return QColor::fromRgbF(mix(accent.redF(), theme.surface.redF()), mix(accent.greenF(), theme.surface.greenF()),
                                mix(accent.blueF(), theme.surface.blueF()));
    };
    theme.accent = accent;
    theme.accentSoft = over(dark ? 0.28 : 0.15);
    theme.selection = over(dark ? 0.5 : 0.2);
    theme.focus = accent;
    return theme;
}

Theme scaledInterfaceTheme(const Theme& theme)
{
    auto resolved = theme;
    auto& m = resolved.metrics;
    for (auto* value : {&m.headerHeight, &m.statusHeight,
         &m.edgeThickness, &m.splitterWidth, &m.cornerRadius,
         &m.padding, &m.spacing, &m.iconSize, &m.groupSplitterWidth}) *value = uiPixels(*value);
    // Font size is independent of interface zoom. Rails must fit the current
    // interface font, and their geometry must agree with the dock surface's insets.
    if (qGuiApp) m.edgeThickness = std::max(m.edgeThickness, QFontMetrics(QGuiApplication::font()).height() + uiPixels(4));
    return resolved;
}

} // namespace window_system
