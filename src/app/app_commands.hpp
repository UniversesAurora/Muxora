// SPDX-License-Identifier: MIT
#pragma once

namespace window_system { class WindowManager; }

namespace muxora {

class LayoutStore;
class SshSetup;
class TerminalSetup;

// Opens the initial workspace in a new window.
void openInitialWindow(window_system::WindowManager& windows);

// The commands that belong to the application rather than to the window
// system. These objects must outlive the command registry's use.
void registerApplicationCommands(window_system::WindowManager& windows, LayoutStore& layout,
                                 const TerminalSetup& terminals, const SshSetup& ssh);

} // namespace muxora
