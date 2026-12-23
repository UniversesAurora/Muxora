#pragma once

#include <QString>
#include <QStringList>

namespace muxora {

class SystemProbe;

// Of the arguments of wsl.exe, those that choose a distribution and a user.
[[nodiscard]] QStringList wslTarget(const QStringList& arguments);

// How a shell of this computer names directories. WSL and Git Bash have their
// own paths for what Windows calls something else.
class ShellPaths {
public:
    ShellPaths(const QString& commandLine, const SystemProbe& system);

    // What a terminal reported, a file URL or a path, as Windows names it.
    // Empty when it is not a directory of this computer: a program such as ssh
    // may report one of another.
    [[nodiscard]] QString toWindows(const QString& reported) const;
    // The command line that starts the shell of WSL in the directory of this
    // computer that an environment variable names, or at home when it is gone.
    // WSLENV has to hand the variable over, as a path.
    [[nodiscard]] QString startingIn(const QString& variable) const;
    // Whether the shell starts in its working directory.
    [[nodiscard]] bool followsWorkingDirectory() const { return distribution_.isEmpty(); }

private:
    [[nodiscard]] QString fromUnix(const QString& path) const;

    QString commandLine_;
    QString distribution_; // Of WSL.
    QString root_;         // Of Git Bash, where its / is.
    QString computer_;
    QString temporary_;
};

} // namespace muxora
