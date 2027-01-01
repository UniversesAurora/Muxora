#pragma once

#include <QStringList>

namespace window_system {
class WindowManager;
}

namespace muxora {

// Rows of the settings page "AI" with what to run once for an AI program to
// be connected. `command` is the one that the AI program starts.
void addAiConnections(window_system::WindowManager& windows, const QStringList& command);

} // namespace muxora
