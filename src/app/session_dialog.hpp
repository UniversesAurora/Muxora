#pragma once

#include "sessions/session_catalog.hpp"
#include "sessions/session_tree.hpp"

#include <window_system/window_manager.hpp>

namespace muxora {

class AgentControl;

// Asks for what a session of the user has, and saves it. One without an ID is
// new and goes to `folder`.
void editSession(window_system::WindowManager& windows, SessionCatalog& catalog, const AppSessionStore::Session& session,
                 const session_tree::Path& folder = {}, AgentControl* agent = nullptr);

} // namespace muxora
