#pragma once

#include "ssh_target.hpp"
#include "terminal/terminal_transport.hpp"

#include <memory>

namespace muxora {

// A shell on a server. It connects and logs in on a thread of its own, writes
// into the terminal what it is doing, and then shares a few threads with all
// others.
class SshShellTransport final : public TerminalTransport {
public:
    SshShellTransport(const SshTarget& target, SshAsk ask, const terminal_core::Size& size, Callbacks callbacks);
    ~SshShellTransport() override;

    // What is written before the shell is there goes to it once it is.
    bool write(QByteArrayView bytes) override;
    void resize(const terminal_core::Size& size) override;
    void close() override;

private:
    class Shell;
    std::shared_ptr<Shell> shell_;
};

} // namespace muxora
