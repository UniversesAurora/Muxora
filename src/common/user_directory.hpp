#pragma once

#include <QString>

namespace muxora {

// Where what the user sets is kept: in `explicitStateDirectory`, or beside a
// portable program, or where the system has it.
[[nodiscard]] QString resolveUserDirectory(const QString& explicitStateDirectory, const QString& executableDirectory);

} // namespace muxora
