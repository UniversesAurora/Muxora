#include "common/foreground.hpp"

#include <windows.h>

namespace muxora {

void letComeToFront(qint64 process)
{
    AllowSetForegroundWindow(DWORD(process));
}

} // namespace muxora
