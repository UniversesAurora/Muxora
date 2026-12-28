#pragma once

#include "terminal/terminal_transport.hpp"

#include <QByteArray>
#include <functional>
#include <memory>
#include <stop_token>

class QIODevice;

namespace muxora {

class DeviceProtocol;

// What a terminal is connected to through a device of Qt, such as a socket. It
// has a thread of its own, since opening one can take long.
class DeviceTransport final : public TerminalTransport {
public:
    using Finish = std::function<void(const TransportEnd& end)>;
    // Called on the thread. Calls `finish` there when the device is over, or
    // when there is none to return. Need not do so once stopped.
    using Open = std::function<std::unique_ptr<QIODevice>(const std::stop_token& stop, const Finish& finish)>;

    // Has something done with the device on its thread. False when none is
    // open. Outlives the transport.
    using Access = std::function<bool(std::function<void(QIODevice& device)>)>;

    // `opening` tells the user what takes so long.
    DeviceTransport(Protocol kind, Open open, const QString& opening, std::unique_ptr<DeviceProtocol> protocol,
                    Callbacks callbacks);
    ~DeviceTransport() override;

    [[nodiscard]] Protocol protocol() const override { return kind_; }

    // What is written before the device is open goes to it once it is.
    bool write(QByteArrayView bytes) override;
    bool writeData(QByteArrayView bytes) override;
    void setText(const TextOptions& options) override;
    [[nodiscard]] qsizetype waiting() const override;
    void hold(bool hold) override;
    void resize(const terminal_core::Size& size) override;
    void close() override;
    [[nodiscard]] Access access() const;

private:
    class Device;
    Protocol kind_;
    std::shared_ptr<Device> device_;
};

} // namespace muxora
