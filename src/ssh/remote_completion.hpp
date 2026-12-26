#pragma once

#include "completion/command_completion.hpp"

#include <QString>
#include <chrono>
#include <functional>
#include <memory>

namespace muxora {

class FileSystem;
class SshConnection;

// Runs read-only shell history and directory queries for command completion over
// at most one auxiliary `exec` channel per SshConnection, closing it after 30
// seconds of idleness and remembering hosts that refuse extra channels or `exec`
// for the rest of the process lifetime.
class RemoteCompletion {
public:
    static constexpr auto defaultIdleTimeout = std::chrono::seconds(30);

    explicit RemoteCompletion(std::chrono::milliseconds idleTimeout = defaultIdleTimeout);
    ~RemoteCompletion();

    RemoteCompletion(const RemoteCompletion&) = delete;
    RemoteCompletion& operator=(const RemoteCompletion&) = delete;

    [[nodiscard]] CommandCompletion::Session sessionFor(
        std::function<QString()> host,
        std::function<std::shared_ptr<SshConnection>()> connection,
        std::function<std::shared_ptr<FileSystem>()> existingFiles = {}) const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace muxora
