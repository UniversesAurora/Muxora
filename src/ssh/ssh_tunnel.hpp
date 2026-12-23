#pragma once

#include "common/answer.hpp"
#include "ssh_forward.hpp"
#include "ssh_target.hpp"

namespace muxora {

using SshTunnelEnd = std::shared_ptr<Answer<bool>>; // Told once nothing listens any more.

// A forwarded port that needs no terminal. It uses a connection to the server
// that is there already, or logs in.
class SshTunnel {
public:
    // Called on other threads, but never once it is destroyed.
    struct Callbacks {
        std::function<void(const QString& text)> progress; // For the user to read.
        std::function<void()> opened;
        std::function<void(const SshError& error)> ended; // Nothing is called after that.
    };

    SshTunnel(const SshTarget& target, const SshForward& forward, bool atServer, SshAsk ask, Callbacks callbacks,
              SshTunnelEnd before = {});
    ~SshTunnel(); // Ends it without waiting.

    // For another one that listens at the same port, and must wait for that.
    [[nodiscard]] SshTunnelEnd end() const;
    [[nodiscard]] const SshTraffic& traffic() const { return *traffic_; }

private:
    class Run;
    std::shared_ptr<SshTraffic> traffic_;
    std::shared_ptr<Run> run_;
};

} // namespace muxora
