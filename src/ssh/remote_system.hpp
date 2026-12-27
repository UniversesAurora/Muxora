#pragma once

#include <QByteArrayView>
#include <QString>
#include <chrono>
#include <functional>
#include <memory>

namespace muxora {

class SshConnection;

// Which system a server runs, as "ubuntu", "macos" or "mikrotik"; empty when
// nothing tells it.

// By what the server says of itself before the login.
struct SystemOfBanner {
    QString system;
    bool certain = false; // Then there is no need to run a command; on network devices that may do harm.
};
[[nodiscard]] SystemOfBanner systemOfBanner(const QString& banner);

// Also by what the command below has put out.
[[nodiscard]] QString remoteSystem(const QString& banner, QByteArrayView output);
[[nodiscard]] QByteArrayView remoteSystemCommand();

// Asks the server beside what else goes on, once for each connection. `done`
// is called on another thread.
void findRemoteSystem(const std::shared_ptr<SshConnection>& connection, std::function<void(const QString& system)> done,
                      std::chrono::milliseconds timeout = std::chrono::seconds(4));

} // namespace muxora
