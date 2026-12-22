// SPDX-License-Identifier: MIT
#include "tab_visual_style.hpp"
#include <window_system/interface_appearance.hpp>

#include <QFontMetrics>
#include <algorithm>

namespace window_system {
namespace {
QColor withAlpha(QColor color, qreal alpha)
{
    color.setAlphaF(color.alphaF() * alpha);
    return color;
}

} // namespace

TabMetrics TabMetrics::forTheme(const Theme& theme, const QFont& font)
{
    TabMetrics metrics;
    for (auto* value : {&metrics.rowHeight, &metrics.rowGap, &metrics.outerMargin, &metrics.radius,
         &metrics.controlRadius, &metrics.accentLine, &metrics.separator, &metrics.edgeFade,
         &metrics.titleFade, &metrics.scrollbar, &metrics.newTabWidth, &metrics.typeWidth,
         &metrics.listWidth, &metrics.controlGap, &metrics.countMinimumWidth, &metrics.verticalInset,
         &metrics.columnGap, &metrics.columnOverlayOutset, &metrics.verticalAccent,
         &metrics.verticalAccentLength, &metrics.verticalIconWidth, &metrics.resizeBand,
         &metrics.iconCollapseTravel, &metrics.cardMargin, &metrics.cardRadius,
         &metrics.folderChipInset, &metrics.folderChipPadding, &metrics.folderChipMargin,
         &metrics.folderDot, &metrics.folderLine, &metrics.folderIndent, &metrics.folderButton})
        *value = uiPixels(*value);
    metrics.folderOutline = uiPixelsF(metrics.folderOutline);
    metrics.iconSize = theme.metrics.iconSize;
    metrics.tile = QSize(std::max(uiPixels(26), metrics.iconSize + uiPixels(10)), std::max(uiPixels(26), metrics.iconSize + uiPixels(10)));
    metrics.rowHeight = std::max(metrics.rowHeight, QFontMetrics(font).height() + uiPixels(10));
    metrics.rowHeight = std::max(metrics.rowHeight, metrics.iconSize + uiPixels(10));
    return metrics;
}

ElevationStyle elevationStyleForTheme(const Theme& theme)
{
    ElevationStyle style;
    style.shadow = theme.widgetShadow;
    style.edge = theme.surfaceEdge;
    style.shadowMultiplier = theme.surfaceShadowMultiplier;
    const bool dark = theme.surface.lightnessF() < 0.5;
    const Theme defaults;
    // A host may replace either neutral token independently. The initial
    // light-theme defaults follow the surface when it becomes dark.
    if (dark && style.edge == defaults.surfaceEdge) style.edge = QColor::fromRgbF(1, 1, 1, 0.07f);
    if (dark && style.shadowMultiplier == defaults.surfaceShadowMultiplier) style.shadowMultiplier = 2;
    style.highContrast = theme.highContrast;
    style.contrastBorder = theme.border;
    style.focusBorder = theme.focus;
    return style;
}

int tabTitleWidth(const QString& title, const QFont& font)
{
    return QFontMetrics(font).size(Qt::TextShowMnemonic | Qt::TextSingleLine, title).width();
}

TabPalette TabPalette::forTheme(const Theme& theme)
{
    TabPalette palette;
    palette.strip = theme.headerBackground;
    palette.active = theme.surface;
    // A wash of the text color reads on light and dark strips alike.
    palette.hover = withAlpha(theme.text, 0.08);
    palette.pressed = withAlpha(theme.text, 0.14);
    palette.text = theme.text;
    palette.mutedText = theme.mutedText;
    palette.accent = theme.accent;
    palette.separator = withAlpha(theme.border, 0.8);
    palette.border = theme.border;
    palette.elevation = elevationStyleForTheme(theme);
    palette.shadow = palette.elevation.shadow;
    palette.tileBorder = WindowStateColor::neutralInactive(withAlpha(theme.accent, 0.35));
    palette.tileHover = WindowStateColor::neutralInactive(withAlpha(theme.accent, 0.12));
    palette.tilePressed = WindowStateColor::neutralInactive(withAlpha(theme.accent, 0.20));
    palette.sectionSeparator = palette.tileBorder;
    return palette;
}

} // namespace window_system
