#pragma once

namespace window_system {
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class AiAccess;
class SshSetup;
class TerminalSetup;

// Saved sessions, OpenSSH hosts and local terminal profiles: session_list,
// session_open, session_save and session_delete.
void addSessionTools(AiAccess& access,
                     window_system::WindowManager& windows,
                     const window_system::QuickWorkspace& workspace,
                     TerminalSetup& terminals,
                     SshSetup& ssh);

} // namespace muxora
