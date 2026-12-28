#include "tcp_transport.hpp"

#include "common/socket.hpp"
#include "device_protocol.hpp"
#include "telnet_protocol.hpp"

#include <QCoreApplication>
#include <QTcpSocket>
#include <utility>

namespace muxora {
namespace {

using Network = TransportEnd::Network;

// While nobody takes its output, a server waits for this much to be read.
constexpr qint64 readBuffer = 256 * 1024;

std::unique_ptr<DeviceTransport> openTcp(const QString& host, int port, TerminalTransport::Protocol kind,
                                         std::unique_ptr<DeviceProtocol> protocol,
                                         TerminalTransport::Callbacks callbacks)
{
    const auto open = [host, port](const std::stop_token& stop, const DeviceTransport::Finish& finish) -> std::unique_ptr<QIODevice> {
        QString error;
        Socket connected = connectTcp(host, port, {}, stop, &error);
        if (!connected) {
            finish({std::nullopt, QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(host, error), Network::Unreachable});
            return nullptr;
        }
        // Qt says the same when the server ends the connection and when it breaks.
        const auto same = std::make_shared<Socket>(sameSocket(connected.get()));
        auto socket = std::make_unique<QTcpSocket>();
        socket->setReadBufferSize(readBuffer);
        socket->setSocketDescriptor(qintptr(connected.release()));
        QObject::connect(socket.get(), &QTcpSocket::disconnected, socket.get(), [same, finish, host] {
            // Servers end it when the user logs out.
            if (!isBroken(std::exchange(*same, {}).get()))
                finish({0, {}});
            else
                finish({std::nullopt, QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(host), Network::Lost});
        });
        return socket;
    };
    return std::make_unique<DeviceTransport>(kind, open, QCoreApplication::translate("Muxora", "Connecting to %1…").arg(host),
                                             std::move(protocol), std::move(callbacks));
}

} // namespace

std::unique_ptr<DeviceTransport> openTelnet(const TelnetTarget& target, const QByteArray& terminal, const terminal_core::Size& size,
                                            TerminalTransport::Callbacks callbacks)
{
    return openTcp(target.host, target.port, TerminalTransport::Protocol::Telnet,
                   std::make_unique<TelnetProtocol>(terminal, size), std::move(callbacks));
}

std::unique_ptr<DeviceTransport> openRaw(const RawTarget& target, TerminalTransport::Callbacks callbacks)
{
    return openTcp(target.host, target.port, TerminalTransport::Protocol::Raw,
                   std::make_unique<DeviceProtocol>(), std::move(callbacks));
}

} // namespace muxora
