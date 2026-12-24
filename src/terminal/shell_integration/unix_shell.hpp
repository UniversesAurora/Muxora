#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <optional>

namespace muxora {

// A script for sh that becomes the user's shell, in $MUXORA_DIRECTORY, and has
// it report its directory and commands.
[[nodiscard]] QString unixShellScript();

// The same for a server, as a command for it to run.
struct RemoteShellOptions {
    QString directory;
    bool asksForVariables = false; // See remoteVariables().
    bool reports = true;           // Its directory and commands.
    QString tmuxSession;           // To run in, or go on with; empty: none.
    QString withoutTmux;           // What to tell the user where there is no tmux.
};
// The mark is what the command writes, among other things, as soon as it is
// sure to work.
struct RemoteShell {
    QByteArray command;
    QByteArray mark;
};
[[nodiscard]] RemoteShell remoteShell(const RemoteShellOptions& options);
// What to type once such a shell has written its mark: "name=value" each.
[[nodiscard]] QByteArray remoteVariables(const QStringList& variables);

// What a shell reports as a file URL.
struct ReportedDirectory {
    QString host;
    QString path;

    [[nodiscard]] static std::optional<ReportedDirectory> parse(const QString& report);
};

} // namespace muxora
