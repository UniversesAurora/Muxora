#pragma once

#include "device_targets.hpp"
#include "device_transport.hpp"

#include <memory>

namespace muxora {

// A terminal on a server or a device that is reached with Telnet. Also for
// what only knows plain TCP: it asks for nothing, so all goes through.
[[nodiscard]] std::unique_ptr<DeviceTransport> openTelnet(const TelnetTarget& target, const QByteArray& terminal,
                                                           const terminal_core::Size& size, TerminalTransport::Callbacks callbacks);

} // namespace muxora
