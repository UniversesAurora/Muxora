#pragma once

#include "terminal/terminal_pane.hpp"

#include <window_system/settings_registry.hpp>

// What people are used to differently with the mouse, the keys and pasting.
namespace muxora::terminal_habits {

void declareSettings(window_system::SettingsRegistry& settings, const QString& category, const QString& programs);
[[nodiscard]] TerminalBehavior behavior(const window_system::SettingsRegistry& settings, const QJsonObject& own);
void apply(const window_system::SettingsRegistry& settings, const QJsonObject& own, TerminalPane& pane);

} // namespace muxora::terminal_habits
