#pragma once

#include "ssh_connection.hpp"

#include <libssh/callbacks.h>

namespace muxora {

// Joins a channel of a connection with a socket. Either side may end its
// direction and still get what the other one sends.
class SshBridge final : public SshUser {
public:
    // Called on the loop: empty once the channel is open, or why it is not.
    using Opened = std::function<void(const QString& error)>;

    // Has the server connect to somewhere.
    SshBridge(std::shared_ptr<SshConnection> connection, const QString& host, int port, Socket socket, Opened opened);
    ~SshBridge() override;

    bool takeTurn() override;

private:
    void toChannel();
    void toSocket();
    void waitFor(short events);

    std::shared_ptr<SshConnection> connection_;
    Socket socket_;
    QByteArray host_;
    int port_;
    Opened opened_; // Until it was called.
    ssh_channel channel_;
    ssh_channel_callbacks_struct callbacks_{};
    bool arrived_ = false;   // Something to read from the channel.
    QByteArray unwritten_;   // What the socket has not taken yet.
    bool socketEnded_ = false;
    bool channelEnded_ = false;
    bool broken_ = false;    // The socket.
    short waitingFor_ = 0;   // Events of the socket that wake the loop.
};

} // namespace muxora
