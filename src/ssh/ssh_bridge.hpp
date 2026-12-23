#pragma once

#include "socket.hpp"
#include "ssh_connection.hpp"
#include "ssh_socks.hpp"

#include <libssh/callbacks.h>

namespace muxora {

// Joins a channel of a connection with a socket. Either side may end its
// direction and still get what the other one sends.
class SshBridge final : public SshUser {
public:
    // Called on the loop: empty once the other end is reached, or why not.
    using Opened = std::function<void(const QString& error)>;

    // Has the server connect to somewhere for whoever is at the socket.
    // Without a host they say where to, with SOCKS.
    [[nodiscard]] static std::shared_ptr<SshBridge> toServer(SshConnection& connection, Socket socket, const QString& host,
                                                             int port, Opened opened = {});
    // Connects from here to somewhere for whoever is at the channel.
    [[nodiscard]] static std::shared_ptr<SshBridge> fromServer(SshConnection& connection, ssh_channel channel,
                                                               const QString& host, int port);
    ~SshBridge() override;

    bool takeTurn() override;

private:
    enum class Step { Ask, Open, Joined };
    struct Connecting;

    SshBridge(SshConnection& connection, bool socketFirst, const QString& host, int port);
    void useChannel(ssh_channel channel);
    [[nodiscard]] bool ask();
    [[nodiscard]] bool open();
    // Nothing yet, or how it went.
    std::optional<bool> openChannel();
    std::optional<bool> openSocket();
    void answer(const QByteArray& bytes);
    void toChannel();
    void toSocket();
    void waitFor(short events);

    SshConnection& connection_;
    const bool socketFirst_; // Who asks: the one at the socket.
    QString host_;
    int port_;
    Opened opened_;
    Step step_;
    SocksConversation socks_;
    QByteArray asked_; // Read, but not used yet.
    std::shared_ptr<Connecting> connecting_;

    Socket socket_;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct callbacks_{};
    bool arrived_ = false; // Something to read from the channel.
    QByteArray unwritten_; // What the socket has not taken yet.
    bool socketEnded_ = false;
    bool channelEnded_ = false;
    bool broken_ = false;  // The socket.
    short waitingFor_ = 0; // Events of the socket that wake the loop.
};

} // namespace muxora
