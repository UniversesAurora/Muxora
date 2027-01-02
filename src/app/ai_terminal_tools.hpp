#pragma once

#include <window_system/layout_model.hpp>

#include <QString>

#include <functional>

namespace window_system {
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class AiAccess;

// What is in terminals, and what is typed there: terminal_read, terminal_wait,
// terminal_run and terminal_input. loginQuestion gives the title of what the
// login of a terminal asks the user now, or nothing.
void addTerminalTools(AiAccess& access, window_system::WindowManager& windows, const window_system::QuickWorkspace& workspace,
                      const std::function<QString(window_system::PaneId)>& loginQuestion);

} // namespace muxora
