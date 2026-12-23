#pragma once

#include "proxy_conversation.hpp"
#include "socket.hpp"
#include "ssh_connection.hpp"

#include <libssh/callbacks.h>

namespace muxora {

// Joins a channel of a connection with a socket. Either side may end its
// direction and still get what the other one sends.
class SshBridge final : public SshUser {
public:
    // Called on the loop: empty once the other end is reached, or why not.
    using Opened = std::function<void(const QString& error)>;

    // Has the server connect to somewhere for whoever is at the socket.
    [[nodiscard]] static std::shared_ptr<SshBridge> toServer(SshConnection& connection, Socket socket, const SshRoute& route,
                                                             Opened opened = {});
    // Connects from here to somewhere for whoever is at the channel.
    [[nodiscard]] static std::shared_ptr<SshBridge> fromServer(SshConnection& connection, ssh_channel channel,
                                                               const SshRoute& route);
    ~SshBridge() override;

    bool takeTurn() override;

private:
    enum class Step { Ask, Open, Joined };
    struct Connecting;

    SshBridge(SshConnection& connection, bool socketFirst, const SshRoute& route);
    void useChannel(ssh_channel channel);
    [[nodiscard]] bool ask();
    [[nodiscard]] bool open();
    // Nothing yet, or how it went.
    using Result = ProxyConversation::Result;
    std::optional<Result> openChannel();
    std::optional<Result> openSocket();
    void answer(const QByteArray& bytes);
    void toChannel();
    void toSocket();
    void waitFor(short events);

    SshConnection& connection_;
    const bool socketFirst_; // Who asks: the one at the socket.
    SshRoute route_;
    Opened opened_;
    Step step_;
    ProxyConversation proxy_;
    QByteArray asked_; // Read, but not used yet.
    std::shared_ptr<Connecting> connecting_;

    Socket socket_;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct callbacks_{};
    bool arrived_ = false; // Something to read from the channel.
    QByteArray unwritten_; // What the socket has not taken yet.
    QByteArray unsent_; // And the channel.
    bool socketEnded_ = false;
    bool channelEnded_ = false;
    bool broken_ = false; // Either.
    short waitingFor_ = 0; // Events of the socket that wake the loop.
};

} // namespace muxora
