#pragma once

#include <QString>
#include <QStringList>

namespace muxora {

class SystemProbe;

// What the arguments of wsl.exe say.
struct WslArguments {
    explicit WslArguments(const QStringList& arguments);

    QString distribution;
    QString distributionId;
    QString user;
    bool hasCommand = false; // Runs something else than the user's shell.
};

// How a shell of this computer names directories. WSL and Git Bash have their
// own paths for what Windows calls something else.
class ShellPaths {
public:
    ShellPaths(const QString& commandLine, const SystemProbe& system);

    // What a terminal reported, a file URL or a path, as Windows names it.
    // Empty when it is not a directory of this computer: a program such as ssh
    // may report one of another.
    [[nodiscard]] QString toWindows(const QString& reported) const;
    // Whether the shell starts in its working directory.
    [[nodiscard]] bool followsWorkingDirectory() const { return distribution_.isEmpty(); }
    [[nodiscard]] const QString& wslDistribution() const { return distribution_; }
    [[nodiscard]] const QString& wslUser() const { return user_; }
    [[nodiscard]] const QString& gitBashRoot() const { return root_; }

private:
    [[nodiscard]] QString fromUnix(const QString& path) const;

    QString distribution_; // Of WSL.
    QString user_;         // Of WSL (--user / -u), empty for default user.
    QString root_;         // Of Git Bash, where its / is.
    QString computer_;
    QString temporary_;
};

} // namespace muxora
