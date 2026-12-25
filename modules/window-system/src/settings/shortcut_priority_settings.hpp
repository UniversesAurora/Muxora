// SPDX-License-Identifier: MIT
#pragma once

#include <QKeyCombination>
#include <QKeySequence>
#include <QList>

namespace window_system {

class SettingsRegistry;

// Which shortcuts go before the global hotkeys of other programs: all, only
// those the user has chosen on the shortcuts page, or none.
void declareShortcutPriority(SettingsRegistry& settings);
[[nodiscard]] bool isShortcutPrioritySetting(const QString& id);
// The settings page leaves this one to the shortcuts page.
[[nodiscard]] bool isShortcutChoiceSetting(const QString& id);

// Whether the user is to choose them.
[[nodiscard]] bool choosesShortcutPriority(const SettingsRegistry& settings);
void setShortcutPriority(SettingsRegistry& settings, const QKeySequence& shortcut, bool priority);
// The strokes of the shortcut that go before other programs, none without priority.
[[nodiscard]] QList<QKeyCombination> strokesWithPriority(const SettingsRegistry& settings, const QKeySequence& shortcut);

} // namespace window_system
