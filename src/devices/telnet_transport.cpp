#include "telnet_transport.hpp"

#include "common/socket.hpp"
#include "device_transport.hpp"
#include "telnet_protocol.hpp"

#include <QTcpSocket>

namespace muxora {

using Network = TransportEnd::Network;

// While nobody takes its output, a server waits for this much to be read.
constexpr qint64 readBuffer = 256 * 1024;

std::unique_ptr<TerminalTransport> openTelnet(const TelnetTarget& target, const QByteArray& terminal, const terminal_core::Size& size,
                                              TerminalTransport::Callbacks callbacks)
{
    const auto open = [target](const std::stop_token& stop, const DeviceTransport::Finish& finish) -> std::unique_ptr<QIODevice> {
        QString error;
        Socket connected = connectTcp(target.host, target.port, {}, stop, &error);
        if (!connected) {
            finish({std::nullopt, QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(target.host, error), Network::Unreachable});
            return nullptr;
        }
        // Qt says the same when the server ends the connection and when it breaks.
        const auto same = std::make_shared<Socket>(sameSocket(connected.get()));
        auto socket = std::make_unique<QTcpSocket>();
        socket->setReadBufferSize(readBuffer);
        socket->setSocketDescriptor(qintptr(connected.release()));
        QObject::connect(socket.get(), &QTcpSocket::disconnected, socket.get(), [same, finish, target] {
            // Servers end it when the user logs out.
            if (!isBroken(std::exchange(*same, {}).get()))
                finish({0, {}});
            else
                finish({std::nullopt, QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(target.host), Network::Lost});
        });
        return socket;
    };
    return std::make_unique<DeviceTransport>(open, QCoreApplication::translate("Muxora", "Connecting to %1…").arg(target.host),
                                             std::make_unique<TelnetProtocol>(terminal, size), std::move(callbacks));
}

} // namespace muxora
