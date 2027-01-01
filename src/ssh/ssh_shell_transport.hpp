#pragma once

#include "ssh_target.hpp"
#include "terminal/terminal_transport.hpp"

#include <memory>
#include <optional>

namespace muxora {

class SshConnection;

// A command that a server is asked to run instead of the shell, and that
// becomes the shell. Not every server can, so it writes a mark once it does;
// without that the shell itself is opened after all.
struct SshShellCommand {
    QByteArray command; // Empty: the shell itself. One that the configuration names goes before.
    QByteArray mark;
    bool asks = false; // For something that others on the server must not see, after the mark.
    QByteArray terminal; // What to call ours, as in TERM. Empty: as the configuration says.
    QString withoutCommand; // Notice when the server does not run `command` (or RemoteCommand replaces it).
};

// A shell on a server. It connects and logs in on a thread of its own, writes
// into the terminal what it is doing, and then shares a few threads with all
// others.
class SshShellTransport final : public TerminalTransport {
public:
    // `waits` is called, on the thread that logs in, when somebody else does
    // that for this one too.
    SshShellTransport(const SshTarget& target, const SshShellCommand& command, SshAsk ask, const terminal_core::Size& size,
                      Callbacks callbacks, std::function<void()> waits = {});
    ~SshShellTransport() override;

    [[nodiscard]] Protocol protocol() const override { return Protocol::Ssh; }

    // What is written before the shell is there goes to it once it is.
    bool write(QByteArrayView bytes) override;
    [[nodiscard]] qsizetype waiting() const override;
    void hold(bool hold) override;
    // Gives the command what it asks for. From any thread, also later.
    [[nodiscard]] std::function<void(const QByteArray& answer)> teller() const;
    // Resolved host key (HostKeyAlias or HostName), user and port of the active connection.
    struct Endpoint {
        QString hostKey;
        QString user;
        int port = 0;
    };

    // The logged-in connection while the shell uses one, and the resolved
    // user@host[:port] of the server. From any thread.
    [[nodiscard]] std::shared_ptr<SshConnection> connection() const;
    // The same for whoever does not have this any more, as long as the shell runs.
    [[nodiscard]] std::function<std::shared_ptr<SshConnection>()> connectionLater() const;
    [[nodiscard]] std::function<QString()> serverLater() const;
    [[nodiscard]] std::function<std::optional<Endpoint>()> endpointLater() const;
    [[nodiscard]] QString server() const;
    void resize(const terminal_core::Size& size) override;
    void close() override;

private:
    class Shell;
    std::shared_ptr<Shell> shell_;
};

} // namespace muxora
