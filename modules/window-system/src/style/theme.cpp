// SPDX-License-Identifier: MIT
#include "window_system/theme.hpp"
#include <window_system/interface_appearance.hpp>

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
         &m.splitterWidth, &m.cornerRadius,
         &m.padding, &m.spacing, &m.iconSize, &m.groupSplitterWidth}) *value = uiPixels(*value);
    return resolved;
}

} // namespace window_system
