#pragma once

#include "ai_access.hpp"

namespace window_system {
class WindowManager;
}
namespace window_system_lua {
class ScriptHost;
}

namespace muxora {

// lua_run.
void addScriptTools(AiAccess& access, const window_system::WindowManager& windows, window_system_lua::ScriptHost& scripts);

} // namespace muxora
