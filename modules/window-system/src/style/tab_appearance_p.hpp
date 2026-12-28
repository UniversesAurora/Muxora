// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/tab_appearance.hpp>
#include <window_system/layout_model.hpp>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

namespace window_system {
class WindowManager;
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
// VS Code's preventPinnedEditorClose: leave a sticky tab open on a keyboard
// close and activate the first non-sticky tab instead (same group first).
[[nodiscard]] bool keepStickyTabOnKeyboardClose(WindowManager& manager, TabId tab);
// Translate only untouched built-in labels. Host/user preset names are content.
[[nodiscard]] QString tabColorDisplayName(const TabColorPreset& preset);
} // namespace window_system
