#pragma once

class QQmlEngine;

namespace window_system {
class WindowManager;
}

namespace muxora {

class TerminalPane;

// Gives a terminal its scroll bar as soon as there is something to scroll to.
void addScrollBar(TerminalPane& pane, window_system::WindowManager& windows, QQmlEngine& engine);

} // namespace muxora
