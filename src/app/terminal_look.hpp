#pragma once

#include "terminal/color_scheme.hpp"

#include <window_system/settings_registry.hpp>

namespace terminal_view {
class TerminalView;
}

// How terminals look: font, colours and cursor, as the user has set them for
// all or for one.
namespace muxora::terminal_look {

// `text` and `colors`: the categories for them.
void declareSettings(window_system::SettingsRegistry& settings, const QString& text, const QString& colors);
// Those of the user, and those that come along.
[[nodiscard]] QVector<window_system::SettingDefinition::Choice> schemeChoices(const QList<ColorScheme>& own);

// `still`: without animations. Returns the colours that it has now.
ColorScheme apply(const window_system::SettingsRegistry& settings, const QJsonObject& own, bool still, terminal_view::TerminalView& view);

} // namespace muxora::terminal_look
