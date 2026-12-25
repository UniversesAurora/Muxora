#pragma once

#include "common/socket.hpp"
#include "ssh_target.hpp"

#include <QString>
#include <optional>

namespace muxora {

// A server that connects to others on behalf of this computer.
struct SshProxy {
    enum class Kind { Socks4, Socks5, Http };
    Kind kind = Kind::Socks5;
    QString host;
    int port = 0;
    QString user; // Empty: it asks for none.

    // "socks5://user@host:port", or with socks4 or http. A password in there
    // is refused, as it would be stored for all to read.
    [[nodiscard]] static std::optional<SshProxy> parse(const QString& text);

    // Has the proxy at the other end of the socket connect to a host, whose
    // name it looks up itself.
    [[nodiscard]] SshError enter(Socket::Handle socket, const QString& password, const QString& to, int toPort,
                                 int timeoutSeconds, const std::stop_token& stop) const;
};

} // namespace muxora
