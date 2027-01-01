#pragma once

#include "ai_access.hpp"

namespace window_system {
class WindowManager;
}

namespace muxora {

// setting_read, setting_write.
void addSettingTools(AiAccess& access, window_system::WindowManager& windows);

} // namespace muxora
