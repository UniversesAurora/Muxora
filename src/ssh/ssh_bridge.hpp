#pragma once

#include "proxy_conversation.hpp"
#include "common/socket.hpp"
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
    // To the agent of this computer that listens at the path. That of Muxora
    // is told that a server asks, and by the session which ones are the same.
    [[nodiscard]] static std::shared_ptr<SshBridge> toAgent(SshConnection& connection, ssh_channel channel, const QString& path,
                                                            const QByteArray& session);
    // To the X server of this computer, for a program that names the cookie.
    [[nodiscard]] static std::shared_ptr<SshBridge> toX11(SshConnection& connection, ssh_channel channel, const QByteArray& cookie,
                                                          bool trusted);
    ~SshBridge() override;

    bool takeTurn() override;

private:
    enum class Step { Ask, Open, Joined };
    struct Connecting;
    // Gets a socket on a thread of its own, as that may take long.
    using Connect = std::function<Socket(Connecting& state)>;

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
    Connect connect_; // For the channel.
    QByteArray cookie_; // Of X11, which the one at the channel has to name first.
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
