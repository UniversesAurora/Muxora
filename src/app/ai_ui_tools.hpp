#pragma once

#include "ai_access.hpp"

namespace window_system {
class QuickWorkspace;
class WindowManager;
} // namespace window_system

namespace muxora {

void addUiTools(AiAccess& access, window_system::WindowManager& windows, const window_system::QuickWorkspace& workspace);

} // namespace muxora
