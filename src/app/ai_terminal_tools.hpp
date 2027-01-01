#pragma once

namespace window_system {
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class AiAccess;

// What is in terminals, and what is typed there: terminal_read, terminal_wait,
// terminal_run and terminal_input.
void addTerminalTools(AiAccess& access, window_system::WindowManager& windows, const window_system::QuickWorkspace& workspace);

} // namespace muxora
