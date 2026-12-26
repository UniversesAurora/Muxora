// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>
#include <QSize>
#include <QString>


namespace window_system {

/// All dimensions are device-independent pixels; Qt supplies the screen scale.
struct ThemeMetrics {
    int controlHeight = 24;
    int headerHeight = 32;
    int statusHeight = 22; // Minimum; larger fonts still expand the global status bar.
    int edgeThickness = 22;
    int paneHeaderHeight = 22;
    int splitterWidth = 1;
    int cornerRadius = 2;
    int padding = 6;
    int spacing = 4;
    int iconSize = 16;
    int groupSplitterWidth = 1;
};

/// Value tokens also available to hosts that paint their own content. By default
/// the light ones, neutral as those of macOS.
struct Theme {
    using Metrics = ThemeMetrics;

    QString name = QStringLiteral("Muxora Light");
    QColor background = QColor(QStringLiteral("#e3e3e6"));
    QColor surface = QColor(QStringLiteral("#ffffff"));
    QColor raisedSurface = QColor(QStringLiteral("#f0f0f2"));
    QColor headerBackground = QColor(QStringLiteral("#f3f3f4"));
    QColor headerText = QColor(QStringLiteral("#262626"));
    QColor text = QColor(QStringLiteral("#262626"));
    QColor mutedText = QColor(QStringLiteral("#6e6e73"));
    QColor border = QColor(QStringLiteral("#d0d0d4"));
    QColor accent = QColor(QStringLiteral("#007aff"));
    QColor accentHover = QColor(QStringLiteral("#0068d9"));
    QColor accentSoft = QColor(QStringLiteral("#d9eaff"));
    QColor buttonHover = QColor(QStringLiteral("#e4e4e7"));
    QColor activeTab = QColor(QStringLiteral("#e0e0e3"));
    QColor inactiveTab = QColor(QStringLiteral("#d9d9dc"));
    QColor edgeTabBackground = QColor(QStringLiteral("#dadade"));
    QColor edgeTabHover = QColor(QStringLiteral("#cdcdd2"));
    QColor edgeTabText = QColor(QStringLiteral("#3a3a3c"));
    QColor statusBackground = QColor(QStringLiteral("#ececee"));
    QColor statusText = QColor(QStringLiteral("#4a4a4d"));
    QColor selection = QColor(QStringLiteral("#cfe3ff"));
    QColor selectionText = QColor(QStringLiteral("#1d1d1f"));
    QColor focus = QColor(QStringLiteral("#0a7aff"));
    QColor danger = QColor(QStringLiteral("#e0333a"));
    QColor checkedIndicatorText = QColor(QStringLiteral("#ffffff"));
    QColor widgetShadow = Qt::black;
    QColor surfaceEdge = QColor::fromRgbF(0, 0, 0, 0.07f);
    qreal surfaceShadowMultiplier = 1;
    bool highContrast = false;
    Metrics metrics;
};

[[nodiscard]] Theme defaultTheme();
/// The same for a dark appearance: what lies further in front is lighter.
[[nodiscard]] Theme darkTheme();
/// Resolves authored dimensions for the application interface zoom.
[[nodiscard]] Theme scaledInterfaceTheme(const Theme& theme);

/// Vector icons render at the exact requested device pixel ratio.
/// Names: app, close, minimize, maximize, restore, add, terminal, files, settings,
/// search, pin, unpin, pin-all, unpin-all, lock, unlock, split-horizontal, split-vertical, detach,
/// window, return, save, command, help, chevron-left/right/up/down, menu-overflow.
/// Unknown names return a null icon. No resources or SVG dependency are needed.
[[nodiscard]] QIcon iconFor(QString name, const Theme& theme = defaultTheme(),
                            QSize size = QSize(16, 16));

} // namespace window_system
