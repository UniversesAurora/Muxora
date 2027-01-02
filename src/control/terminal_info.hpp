#pragma once

#include <QString>

namespace window_system {
struct TabOptions;
}

namespace muxora {

class TerminalPane;

// A terminal as scripts and AI programs see it. The words stay the same in
// all languages.
struct TerminalInfo {
    QString type;   // "local", "ssh", "telnet", "raw" or "serial".
    QString status; // "connected", "connecting", "retrying", "waiting" or "disconnected".
    QString directory; // As far as its shell tells.
    int columns = 0;
    int rows = 0;
};
[[nodiscard]] TerminalInfo terminalInfo(const TerminalPane& pane, const window_system::TabOptions& options);

} // namespace muxora
