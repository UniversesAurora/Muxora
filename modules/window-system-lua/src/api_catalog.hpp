// SPDX-License-Identifier: MIT
#pragma once
#include <QByteArray>
#include <QStringList>
#include <span>

namespace window_system_lua {
class ScriptHost;

struct LuaApiParameter {
    const char *name;
    const char *type;
    bool optional;
    const char *description;
};

struct LuaApiFunction {
    const char *group;
    const char *name;
    std::span<const LuaApiParameter> parameters;
    const char *returns;
    const char *description;
    // Empty for pure-Lua adapters and host service methods outside WindowSystemLua.
    const char *hostHandler = "";
    bool directPassthrough = true;
};

[[nodiscard]] std::span<const LuaApiFunction> luaApiCatalog();
[[nodiscard]] QByteArray luaBootstrapGroups();
[[nodiscard]] QStringList registeredHostHandlers(const ScriptHost &host);
} // namespace window_system_lua
