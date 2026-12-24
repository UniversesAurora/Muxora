#pragma once

#include <QtGlobal>

namespace muxora {

// The system lets only the program that the user works with bring a window to
// the front. Passes that on to another one.
void letComeToFront(qint64 process);

} // namespace muxora
