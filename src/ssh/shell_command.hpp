#pragma once

#include "common/socket.hpp"

#include <QProcess>
#include <memory>
#include <mutex>

namespace muxora {

// Has a process run a command as the user's shell would, for the options of
// OpenSSH that hold one.
void runInShell(QProcess& process, const QString& command);

// A command that stands in for the network, as with ProxyCommand: what is
// written to the socket it reads, and the other way round.
class CommandSocket {
public:
    // Returns at once. The command ends with the socket, and the socket with
    // the command.
    [[nodiscard]] static CommandSocket start(const QString& command);

    [[nodiscard]] Socket take() { return std::move(socket_); }
    // What it has complained about so far.
    [[nodiscard]] QString errors() const;

private:
    struct Errors {
        std::mutex mutex;
        QByteArray text;
    };
    Socket socket_;
    std::shared_ptr<Errors> errors_ = std::make_shared<Errors>();
};

} // namespace muxora
