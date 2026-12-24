#pragma once

#include <QString>

namespace muxora {

// The program that the user opens text files with; empty: none is known.
[[nodiscard]] QString textEditor();
// Whether opening the file would run it, as a program or a script.
[[nodiscard]] bool isProgram(const QString& file);

} // namespace muxora
