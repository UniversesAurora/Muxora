#pragma once

#include "socket.hpp"
#include "ssh_connection.hpp"

namespace muxora {

// Listens on this computer, and has the server connect for its clients.
class SshLocalListener final : public SshUser {
public:
    SshLocalListener(SshConnection& connection, const SshForward& forward, std::vector<Socket> sockets)
        : connection_(connection), forward_(forward), sockets_(std::move(sockets)) {}
    ~SshLocalListener() override;

    bool takeTurn() override;

private:
    SshConnection& connection_;
    SshForward forward_;
    std::vector<Socket> sockets_;
    bool watched_ = false;
};

// Has the server listen, and connects from here for its clients.
class SshRemoteListener final : public SshUser {
public:
    // Called on the loop: empty once the server listens, or why not.
    using Opened = std::function<void(const QString& error)>;

    SshRemoteListener(SshConnection& connection, const SshForward& forward, Opened opened = {})
        : connection_(connection), forward_(forward), opened_(std::move(opened)) {}

    // SSH_AGAIN until the server has answered. For the thread that logs in;
    // the turns do it otherwise.
    int listen();
    [[nodiscard]] QString problem() const; // Why it did not work out.
    [[nodiscard]] int port() const { return forward_.port; } // Which the server may choose.

    bool takeTurn() override;

private:
    enum class Step { Ask, Listen, End };

    [[nodiscard]] QByteArray address() const;

    SshConnection& connection_;
    SshForward forward_;
    Opened opened_;
    Step step_ = Step::Ask;
};

} // namespace muxora
