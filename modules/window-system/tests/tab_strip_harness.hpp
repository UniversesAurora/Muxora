// SPDX-License-Identifier: MIT
#pragma once
// Drives a tab strip controller directly, as the Quick tab bar does: a fixed
// size, font and direction, not shown, without animations. The strip fills
// its window, as a top-level Widgets tab bar did.
#include "docking/tab_strip_controller.hpp"
#include <QGuiApplication>

namespace window_system {
inline TabStripEnvironment stripEnvironment(QSize size = {})
{
    TabStripEnvironment environment;
    environment.size = size;
    environment.windowArea = QRect(QPoint(), size);
    environment.font = QGuiApplication::font();
    environment.animations = false;
    return environment;
}

inline void resize(TabStripController& strip, QSize size)
{
    auto environment = strip.environment();
    environment.size = size;
    environment.windowArea = QRect(QPoint(), size);
    strip.setEnvironment(std::move(environment));
}

inline void setFont(TabStripController& strip, const QFont& font)
{
    auto environment = strip.environment();
    environment.font = font;
    strip.setEnvironment(std::move(environment));
}

inline void setLayoutDirection(TabStripController& strip, Qt::LayoutDirection direction)
{
    auto environment = strip.environment();
    environment.direction = direction;
    strip.setEnvironment(std::move(environment));
}
// A wheel step at a strip-local point, as the tab bar routes it.
inline bool scrollAt(TabStripController& strip, QPoint local, QPoint delta)
{
    const auto decision = strip.routeScroll(local, delta);
    return decision.action != TabWheelDecision::Action::Ignore && strip.applyScroll(decision);
}
} // namespace window_system
