// SPDX-License-Identifier: MIT
#pragma once

namespace window_system {

// The largest width or height the window system accepts or stores, the same
// bound as Qt's QWIDGETSIZE_MAX.
constexpr int maximumSize = (1 << 24) - 1;

} // namespace window_system
