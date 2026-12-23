#pragma once

#include <QString>

namespace muxora {

struct LocalProgram;

// Prepares the start of a shell. When integrated, it reports its directory and
// where its prompt and commands start and end; that takes a few lines which it
// gets on the way, and no file of the user changes. A program that is not a
// shell, or one that was told what to run, stays as it is.
//
// directory is where a shell of WSL starts, as Windows names it; empty for its
// own choice. The others start in the working directory of the program.
void prepareShell(LocalProgram& program, const QString& directory, bool integrated);

} // namespace muxora
