#pragma once

#include "terminal/terminal_transport.hpp"

#include <QString>
#include <memory>

namespace muxora {

struct TelnetTarget {
    static constexpr int usualPort = 23;

    QString host;
    int port = usualPort;
};

// A terminal on a server or a device that is reached with Telnet. Also for
// what only knows plain TCP: it asks for nothing, so all goes through.
[[nodiscard]] std::unique_ptr<TerminalTransport> openTelnet(const TelnetTarget& target, const QByteArray& terminal,
                                                           const terminal_core::Size& size, TerminalTransport::Callbacks callbacks);

} // namespace muxora
