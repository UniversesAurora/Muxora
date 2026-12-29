// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

class QCoreApplication;

namespace muxora {

struct StartupOptions {
    struct Request {
        enum class Kind { Server, Terminal, Script };
        Kind kind;
        // What finds the server, the profile (empty: the usual one), or the file.
        QString name;
        bool operator==(const Request&) const = default;
    };

    std::optional<bool> restore; // Unset: as in the settings.
    bool smoke = false;
    QString screenshot;
    QString command;
    QList<Request> requests; // In the order given.
    QString directory;       // Locally resolved directory for local terminals.
    QString remoteDirectory; // Raw --directory value as given, for SSH servers.
    bool newWindow = false;

    // Whether there is something to open.
    [[nodiscard]] bool opens() const;
};

// The state directory decides the language, which the option descriptions
// need; so it is read before the options are parsed. Empty when not given.
[[nodiscard]] QString stateDirectoryArgument(const QStringList& arguments);

// Nothing, with the reason, when they cannot be understood. Relative paths
// start from `workingDirectory`.
[[nodiscard]] std::optional<StartupOptions> readStartupOptions(const QStringList& arguments, const QString& workingDirectory,
                                                               QString* error);

// Prints help, the version or an error and ends the process when asked to.
[[nodiscard]] StartupOptions parseStartupOptions(const QCoreApplication& app);

} // namespace muxora
