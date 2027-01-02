#pragma once

class QQmlEngine;

namespace window_system {
class SettingsRegistry;
}

namespace muxora {

class TerminalPane;

// Lets the wheel scroll a terminal, and gives it a scroll bar as soon as there
// is something to scroll to.
void addScrolling(TerminalPane& pane, window_system::SettingsRegistry& settings, QQmlEngine& engine);

} // namespace muxora
