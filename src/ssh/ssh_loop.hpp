#pragma once

#include "common/socket.hpp"

#include <QList>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

struct ssh_event_struct;

namespace muxora {

class SshConnection;

// A thread that moves the data of connections that are logged in. A few of
// them serve every connection there is; libssh allows only one thread at a
// time for a session, so a connection stays with its loop. They run until
// the process ends.
class SshLoop {
public:
    // The one with the fewest connections, or a new one. From any thread.
    [[nodiscard]] static SshLoop& next();

    // Runs a task on the thread, after those posted before.
    void post(std::function<void()> task);

    // On the thread only.
    void add(SshConnection& connection);
    void remove(SshConnection& connection);
    [[nodiscard]] ssh_event_struct* event() const { return event_; }

private:
    SshLoop();
    void run();
    void runTasks();
    [[nodiscard]] uint64_t arrived() const;

    ssh_event_struct* event_;
    Socket wake_;     // Written to when there are tasks.
    Socket wakeable_; // Read by the thread.
    std::mutex mutex_;
    std::vector<std::function<void()>> tasks_;
    uint64_t woken_ = 0; // Times.
    QList<SshConnection*> connections_;
    std::atomic<int> load_ = 0; // Connections it was chosen for.
};

} // namespace muxora
