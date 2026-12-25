#pragma once

#include "device_targets.hpp"
#include "device_transport.hpp"

#include <memory>

namespace muxora {

struct SerialPort {
    QString name;
    QString description; // Of the device, as far as the system knows it.
};
[[nodiscard]] QList<SerialPort> serialPorts();

// A device at a serial port. One that is unplugged counts as a lost network,
// so the terminal goes on once it is back.
[[nodiscard]] std::unique_ptr<DeviceTransport> openSerial(const SerialTarget& target, TerminalTransport::Callbacks callbacks);

// To be called with the device of such a transport.
// Returns why not, when the port then goes on at the speed it had.
[[nodiscard]] QString setBaudRate(QIODevice& port, int baudRate);
// What many boot loaders and switches wait for.
void sendBreak(QIODevice& port);

} // namespace muxora
