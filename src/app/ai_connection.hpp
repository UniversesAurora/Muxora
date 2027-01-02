#pragma once

#include <QStringList>

namespace window_system {
class WindowManager;
}

namespace muxora {

class AiNetwork;

// Rows of the settings page "AI" with what to run once for an AI program to
// be connected. `command` is the one that the AI program starts.
void addAiConnections(window_system::WindowManager& windows, const QStringList& command);
// The same for AI programs that take an address.
void addAiConnections(window_system::WindowManager& windows, AiNetwork& network);

} // namespace muxora
