#pragma once

namespace window_system {
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class AiAccess;

// Windows, tabs and panes, and the commands that change them: state_read,
// command_list and command_run.
void addWindowTools(AiAccess& access, window_system::WindowManager& windows, const window_system::QuickWorkspace& workspace);

} // namespace muxora
