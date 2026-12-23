#pragma once

#include "socket.hpp"
#include "ssh_connection.hpp"

#include <vector>

namespace muxora {

// A port that is passed on to somewhere else, as LocalForward, RemoteForward
// and DynamicForward of the OpenSSH configuration describe it.
struct SshForward {
    QString address; // To listen at. Empty: for this computer only; "*": for all.
    int port = 0;
    QString host; // Where to. Empty: wherever each client asks for, with SOCKS.
    int hostPort = 0;

    [[nodiscard]] static std::optional<SshForward> parse(const QStringList& words);
    [[nodiscard]] QString text() const;
};

// Listens on this computer, and passes clients on through the connection for
// as long as that lasts.
class SshListener final : public SshUser {
public:
    SshListener(SshConnection& connection, const SshForward& forward, std::vector<Socket> sockets)
        : connection_(connection), forward_(forward), sockets_(std::move(sockets)) {}
    ~SshListener() override;

    bool takeTurn() override;

private:
    SshConnection& connection_;
    SshForward forward_;
    std::vector<Socket> sockets_;
    bool watched_ = false;
};

} // namespace muxora
