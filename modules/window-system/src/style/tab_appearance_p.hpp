// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/tab_appearance.hpp>
#include <window_system/layout_model.hpp>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

namespace window_system {
[[nodiscard]] const QStringList& tabBarPlacementNames();
[[nodiscard]] const QStringList& tabRowExpansionNames();
[[nodiscard]] QJsonArray tabColorsToJson(const QVector<TabColorPreset>& presets);
[[nodiscard]] QString tabColorsError(const QJsonValue& palette);
[[nodiscard]] QVector<TabColorPreset> tabColorsFromJson(const QJsonArray& palette);
[[nodiscard]] inline bool guardsShortcut(StickyTabCloseGuard guard)
{
    return guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Keyboard;
}
[[nodiscard]] inline bool guardsMiddleClick(StickyTabCloseGuard guard)
{
    return guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Mouse;
}
// Translate only untouched built-in labels. Host/user preset names are content.
[[nodiscard]] QString tabColorDisplayName(const TabColorPreset& preset);
} // namespace window_system
