#pragma once

#include <lua_runtime/script_runtime.hpp>

namespace muxora {

lua_runtime::ScriptResult invokeClipboardService(const QString &method, const QVariantList &args, int maximumBytes);

} // namespace muxora
