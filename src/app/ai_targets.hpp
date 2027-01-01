#pragma once

#include "ai_access.hpp"

#include <window_system/command_registry.hpp>

namespace window_system {
class WindowManager;
}

namespace muxora {

// How AI programs see the id of a window, group, tab or pane: long ones cost
// them much and say no more.
[[nodiscard]] QString shortId(const QUuid& id);

// What the argument "target" of a call names. Without one: the terminal the AI
// program runs in, else what the user is looking at. Throws AiError when there
// is no such thing.
[[nodiscard]] window_system::CommandContext targetOf(const AiCall& call, const window_system::WindowManager& windows);

} // namespace muxora
