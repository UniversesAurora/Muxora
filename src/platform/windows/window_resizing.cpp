#include "common/window_resizing.hpp"

#include <qt_windows.h>

namespace muxora {

bool resizesWindow()
{
    GUITHREADINFO info{.cbSize = sizeof(GUITHREADINFO)};
    return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMOVESIZE);
}

} // namespace muxora
