// SPDX-License-Identifier: MIT
#pragma once

#include <QKeyCombination>
#include <QKeySequence>
#include <QList>
#include <QSet>
#include <QString>

namespace window_system {

class SettingsRegistry;

// Which shortcuts go before the global hotkeys of other programs: all, only
// those the user has chosen on the shortcuts page, or none.
void declareShortcutPriority(SettingsRegistry& settings);
[[nodiscard]] bool isShortcutPrioritySetting(const QString& id);
[[nodiscard]] bool isSkipContentSetting(const QString& id);
[[nodiscard]] QSet<QString> effectiveCommandsToSkipContent(const SettingsRegistry& settings, const QSet<QString>& defaults);
// The settings page leaves this one to the shortcuts page.
[[nodiscard]] bool isShortcutChoiceSetting(const QString& id);

// Whether the user is to choose them.
[[nodiscard]] bool choosesShortcutPriority(const SettingsRegistry& settings);
void setShortcutPriority(SettingsRegistry& settings, const QKeySequence& shortcut, bool priority);
// Whether a stroke of the shortcut goes before other programs, while those before it are made.
[[nodiscard]] bool hasPriority(const SettingsRegistry& settings, const QKeySequence& shortcut, int stroke = 0);

} // namespace window_system
