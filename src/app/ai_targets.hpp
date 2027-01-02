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

// The whole of one that shortId() gave, for commands. Anything else as it is,
// such as the name of a toolbar. Throws AiError when it could be several.
[[nodiscard]] QString fullId(const QString& id, const window_system::WindowManager& windows);

// What the argument "target" of a call names. Without one: the terminal the AI
// program runs in, else what the user is looking at. Throws AiError when there
// is no such thing.
[[nodiscard]] window_system::CommandContext targetOf(const AiCall& call, const window_system::WindowManager& windows);

// What an answer says about a window that has just asked something.
[[nodiscard]] QString openDialogText(const QString& title);
// The same about the window of a login, which the AI may answer itself.
[[nodiscard]] QString loginDialogText(const QString& title);

} // namespace muxora
