#pragma once

#include <QString>

namespace muxora {

class SystemProbe;

// How a shell of this computer names directories. WSL and Git Bash have their
// own paths for what Windows calls something else.
class ShellPaths {
public:
    ShellPaths(const QString& commandLine, const SystemProbe& system);

    // What a terminal reported, a file URL or a path, as Windows names it.
    // Empty when it is not a directory of this computer: a program such as ssh
    // may report one of another.
    [[nodiscard]] QString toWindows(const QString& reported) const;
    // The command line that starts the shell in a directory toWindows() gave.
    // It is the same as before when the shell follows its working directory.
    [[nodiscard]] QString startingIn(const QString& directory) const;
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
