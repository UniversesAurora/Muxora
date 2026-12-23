#pragma once

#include "ssh_forward.hpp"
#include "ssh_target.hpp"

namespace muxora {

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

    SshTunnel(const SshTarget& target, const SshForward& forward, bool atServer, SshAsk ask, Callbacks callbacks);
    ~SshTunnel(); // Ends it without waiting.

    [[nodiscard]] const SshTraffic& traffic() const { return *traffic_; }

private:
    class Run;
    std::shared_ptr<SshTraffic> traffic_;
    std::shared_ptr<Run> run_;
};

} // namespace muxora
