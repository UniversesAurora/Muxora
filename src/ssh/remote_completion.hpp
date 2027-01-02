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

    // Process-lifetime refusal map kept separate from transient auxiliary channels
    // so releasing idle channels does not retry hosts that already refused exec.
    struct Refusals;
    [[nodiscard]] static std::shared_ptr<Refusals> createRefusals();

    explicit RemoteCompletion(std::chrono::milliseconds idleTimeout = defaultIdleTimeout,
                              std::chrono::milliseconds dynamicCommandTimeout = CommandCompletion::defaultCommandTimeout,
                              std::shared_ptr<Refusals> refusals = {});
    ~RemoteCompletion();

    RemoteCompletion(const RemoteCompletion&) = delete;
    RemoteCompletion& operator=(const RemoteCompletion&) = delete;

    [[nodiscard]] CommandCompletion::Session sessionFor(
        const std::function<QString()>& host,
        const std::function<std::shared_ptr<SshConnection>()>& connection,
        std::function<std::shared_ptr<FileSystem>()> existingFiles = {}) const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace muxora
