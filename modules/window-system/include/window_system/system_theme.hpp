// SPDX-License-Identifier: MIT
#pragma once

namespace window_system {
class WindowManager;

// Declares the setting of the accent color, and gives the manager the theme for
// it and for the light or dark appearance of the system, now and whenever one of
// them changes.
void followSystemTheme(WindowManager& manager);

} // namespace window_system
