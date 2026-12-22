#pragma once

#include <qt_windows.h>

#include <memory>
#include <type_traits>

namespace muxora::windows {

struct CloseHandleDeleter {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using UniqueHandle = std::unique_ptr<std::remove_pointer_t<HANDLE>, CloseHandleDeleter>;

// CreateFile and CreateNamedPipe report failure with a value of their own.
inline UniqueHandle ownFile(HANDLE handle)
{
    return UniqueHandle(handle == INVALID_HANDLE_VALUE ? nullptr : handle);
}

} // namespace muxora::windows
