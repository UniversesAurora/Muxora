#pragma once

#include "terminal/text_options.hpp"

#include <window_system/settings_registry.hpp>

namespace muxora::terminal_text {

// How servers and devices write text, as the user has set it for all or for
// one of them.
inline const QString encoding = QStringLiteral("terminal.encoding");
inline const QString enterSends = QStringLiteral("terminal.enterSends");
inline const QString localEcho = QStringLiteral("terminal.localEcho");

// The encoding of one terminal that the user has chosen there, in the state of
// its pane.
inline const QString encodingKey = QStringLiteral("encoding");

void declareSettings(window_system::SettingsRegistry& settings);
[[nodiscard]] TextOptions options(const window_system::SettingsRegistry& settings, const QJsonObject& own);

} // namespace muxora::terminal_text
