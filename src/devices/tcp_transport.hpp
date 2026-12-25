#pragma once

#include "device_targets.hpp"
#include "device_transport.hpp"

#include <memory>

namespace muxora {

// A terminal on a server or a device that is reached with Telnet.
[[nodiscard]] std::unique_ptr<DeviceTransport> openTelnet(const TelnetTarget& target, const QByteArray& terminal,
                                                           const terminal_core::Size& size, TerminalTransport::Callbacks callbacks);

// A plain TCP connection, over which every byte goes as it is.
[[nodiscard]] std::unique_ptr<DeviceTransport> openRaw(const RawTarget& target, TerminalTransport::Callbacks callbacks);

} // namespace muxora
