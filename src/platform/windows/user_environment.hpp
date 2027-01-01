#pragma once

#include <QProcessEnvironment>

namespace muxora {

// As the system gives it to programs the user starts from the desktop, without
// what the programs that led to this one have added.
[[nodiscard]] QProcessEnvironment userEnvironment();

} // namespace muxora
