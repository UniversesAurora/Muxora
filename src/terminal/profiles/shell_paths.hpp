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

// How a shell of this computer names directories and arguments. WSL, Git Bash,
// MSYS2 and Cygwin have their own paths for what Windows calls something else.
class ShellPaths {
public:
    enum class Kind {
        PowerShell,
        Cmd,
        GitBash, // Also MSYS2 (/c/...).
        Cygwin,  // (/cygdrive/c/...).
        Wsl,     // (/mnt/c/..., \\wsl.localhost\<distro>\... -> /...).
    };

    ShellPaths(const QString& commandLine, const SystemProbe& system);

    // What a terminal reported, a file URL or a path, as Windows names it.
    // Empty when it is not a directory of this computer: a program such as ssh
    // may report one of another.
    [[nodiscard]] QString toWindows(const QString& reported) const;
    // A local Windows file path as this shell names it (unquoted).
    [[nodiscard]] QString fromWindows(const QString& windowsPath) const;
    // Formats one dropped file path for this shell (quoted).
    [[nodiscard]] QString formatDroppedPath(const QString& path) const;
    // Formats dropped file paths for insertion into this shell, space-separated
    // with no trailing newline; empty if any path contains control characters.
    [[nodiscard]] QString formatDroppedPaths(const QStringList& paths) const;
    [[nodiscard]] static QString quote(const QString& path, Kind kind);

    // Whether the shell starts in its working directory.
    [[nodiscard]] bool followsWorkingDirectory() const { return distribution_.isEmpty(); }
    [[nodiscard]] const QString& wslDistribution() const { return distribution_; }
    [[nodiscard]] const QString& wslUser() const { return user_; }
    [[nodiscard]] const QString& gitBashRoot() const { return root_; }

private:
    [[nodiscard]] QString fromUnix(const QString& path) const;

    Kind kind_ = Kind::Cmd;
    QString distribution_; // Of WSL.
    QString user_;         // Of WSL (--user / -u), empty for default user.
    QString root_;         // Of Git Bash / MSYS2 / Cygwin, where its / is.
    QString computer_;
    QString temporary_;
};

} // namespace muxora
