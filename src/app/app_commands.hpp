// SPDX-License-Identifier: MIT
#pragma once

namespace window_system { class WindowManager; }

namespace muxora {

class LayoutStore;
class TerminalSetup;

// Opens the initial workspace in a new window.
void openInitialWindow(window_system::WindowManager& windows);

// The commands that belong to the application rather than to the window
// system. Both objects must outlive the command registry's use.
void registerApplicationCommands(window_system::WindowManager& windows, LayoutStore& layout,
                                 const TerminalSetup& terminals);

} // namespace muxora
