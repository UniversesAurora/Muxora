#pragma once

#include <QString>
#include <QStringList>
#include <optional>

namespace muxora {

struct LocalProgram;

// Prepares the start of a shell. When integrated, it reports its directory and
// where its prompt and commands start and end; that takes a few lines which it
// gets on the way, and no file of the user changes. A program that is not a
// shell, or one that was told what to run, stays as it is.
//
// directory is where a shell of WSL starts, as Windows names it; empty for its
// own choice. The others start in the working directory of the program.
//
// With a key, sz and rz in the shell of WSL ask for a ShellTransfer: ZMODEM does
// not get through the console of Windows.
void prepareShell(LocalProgram& program, const QString& directory, bool integrated, const QString& transferKey = {});

// What such a shell asks for, in an OSC of our own. The key tells it from one by
// any other program, such as one on a server.
struct ShellTransfer {
    bool toUser = false; // sz, with the files; otherwise rz, with the folder.
    QStringList paths;   // As the shell names them.

    [[nodiscard]] static std::optional<ShellTransfer> parse(const QString& command, const QString& key);
};

} // namespace muxora
