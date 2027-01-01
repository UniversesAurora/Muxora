#pragma once

#include <QString>
#include <memory>

class QProcess;

namespace muxora {

// Binds a child QProcess (before start()) to an OS process-tree guard so that
// terminating the guard cleans up both the direct child and any grandchildren
// it spawns (e.g. ssh -G running Match exec).
class ProcessTree {
public:
    virtual ~ProcessTree() = default;
    virtual void terminate() = 0;
};

// Configures `process` before `process.start()` so the spawned process enters
// the tree atomically at creation time. Returns null with `*error` populated
// when process-tree containment cannot be established.
[[nodiscard]] std::unique_ptr<ProcessTree> attachProcessTree(QProcess& process, QString* error);

} // namespace muxora
