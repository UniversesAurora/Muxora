#pragma once

#include "terminal/terminal_transport.hpp"

#include <QString>
#include <memory>

namespace muxora {

struct SerialTarget {
    enum class Parity { None, Even, Odd, Space, Mark };
    enum class StopBits { One, OneAndHalf, Two };
    enum class FlowControl { None, Hardware, Software };

    QString port; // As the system calls it, such as COM3.
    int baudRate = 115200;
    int dataBits = 8;
    Parity parity = Parity::None;
    StopBits stopBits = StopBits::One;
    FlowControl flowControl = FlowControl::None;
};

// A device at a serial port. One that is unplugged counts as a lost network,
// so the terminal goes on once it is back.
[[nodiscard]] std::unique_ptr<TerminalTransport> openSerial(const SerialTarget& target, TerminalTransport::Callbacks callbacks);

} // namespace muxora
