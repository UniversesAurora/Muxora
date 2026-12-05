// SPDX-License-Identifier: MIT
#pragma once

namespace window_system {

// How a transient panel (the command palette, the window selector) behaves:
// it closes when the user presses outside it, and a modal one blocks only its
// owner window.
struct FloatingPanelOptions {
    bool dismissOnOutsidePress = true;
    bool modal = false;
};

} // namespace window_system
