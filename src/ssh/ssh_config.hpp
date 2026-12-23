#pragma once

#include "ssh_target.hpp"

#include <QMap>
#include <stop_token>

namespace muxora {

// What the OpenSSH configuration says about a server, worked out as ssh does:
// of each option the first value that applies counts. libssh can read these
// files too, but on Windows it knows neither patterns in Include nor Match
// exec, and it skips a third of the options everywhere.
class SshConfig {
public:
    // Reads the files each time, since they may have changed. Runs what Match
    // exec names, so only for a server that the user wants to connect to.
    [[nodiscard]] static SshConfig resolve(const SshTarget& target, const std::stop_token& stop = {});
    // Where ssh keeps what is for all users of this computer.
    [[nodiscard]] static QString systemDirectory();
    // Holds the user's configuration, unless the target names another one.
    [[nodiscard]] static QString userDirectory();

    // Where to connect to, and as whom.
    [[nodiscard]] QString host() const { return host_; }
    [[nodiscard]] QString user() const;
    [[nodiscard]] int port() const;

    // Of the options by their names in lower case. Those given more than once
    // that add up, like identityfile, have several lines.
    [[nodiscard]] QList<QStringList> lines(const QByteArray& option) const { return options_.value(option); }
    [[nodiscard]] QStringList words(const QByteArray& option) const { return options_.value(option).value(0); }
    [[nodiscard]] QString value(const QByteArray& option) const { return words(option).join(u' '); }
    [[nodiscard]] bool enabled(const QByteArray& option, bool usual) const;
    // Also of "1m30s".
    [[nodiscard]] int seconds(const QByteArray& option, int usual) const { return duration(value(option), usual); }
    [[nodiscard]] static int duration(const QString& text, int usual);

    // Puts in what stands for something else, such as %h for the host.
    [[nodiscard]] QString expand(const QString& text) const;
    // And ~ and ${VARIABLES}, in an option that names a file.
    [[nodiscard]] QString expandPath(const QString& path) const;

    // What to run instead of a shell. Empty: nothing.
    [[nodiscard]] QString remoteCommand() const;
    // "name=value" to set there, of SendEnv and then of SetEnv.
    [[nodiscard]] QStringList environment() const;

    // Files that are there and cannot be read.
    [[nodiscard]] const QStringList& unreadable() const { return unreadable_; }

    bool operator==(const SshConfig&) const = default;

private:
    class Reader;

    SshTarget target_;
    QString host_;
    QMap<QByteArray, QList<QStringList>> options_;
    QStringList unreadable_;
};

} // namespace muxora
