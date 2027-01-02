// SPDX-License-Identifier: MIT
#pragma once
#include <lua_runtime/script_runtime.hpp>
#include <window_system/command_registry.hpp>
#include <QByteArray>
#include <QObject>
#include <chrono>
#include <functional>
#include <memory>

namespace window_system {
class WindowManager;
}
namespace window_system_lua {

// LuaLS type declarations (---@meta) for the muxora global table.
[[nodiscard]] QByteArray luaTypeDeclarations();

// Owns one script generation and its registrations. Lua is loaded when there
// is something to run, and released when it has been idle for a while, holds no
// suspended tasks or callbacks and has no configuration. Only stable IDs and value
// descriptions cross the worker boundary; Qt objects stay on the GUI thread.
class ScriptHost final : public QObject {
    Q_OBJECT
  public:
    using ServiceHandler = lua_runtime::ScriptRuntime::HostHandler;
    explicit ScriptHost(window_system::WindowManager *manager, QObject *parent = nullptr);
    ~ScriptHost() override;
    void setServiceHandler(ServiceHandler handler);
    // Component-owned methods, e.g. ssh.connect/sftp.list, are removed with
    // their provider. Built-in names cannot be replaced by an extension.
    bool registerService(QString method, ServiceHandler handler, QObject *owner = nullptr);
    bool removeService(const QString &method);
    // On the next initialize(), prepend directory/?.lua and directory/?/init.lua
    // to the standard package.path. Module loading and caching follow Lua.
    void setModuleDirectory(QString directory);
    void setIdleTimeout(std::chrono::milliseconds timeout);
    void initialize(QString source = {}, QString name = QStringLiteral("init.lua"));
    void unload();
    // Needs no initialize() before.
    quint64 run(const QString &source, const QString &name = {}, window_system::CommandContext context = {});
    bool invokeCommand(const QString &command, const window_system::CommandContext &context);
    void publishEvent(QString name, QVariant payload = {}, QVariantMap context = {});
    // As if the scripts had called events.off for each.
    void endSubscriptions(const QString& event);
    [[nodiscard]] bool ready() const;
    [[nodiscard]] QVariantMap resourceCounts() const;
    [[nodiscard]] lua_runtime::ScriptRuntime *runtime() const;
  signals:
    void initialized(bool ok, QString error);
    void scriptError(QString message);
    void logMessage(QString message);
    void subscribed(QString event);

  private:
    friend QStringList registeredHostHandlers(const ScriptHost &host);
    struct Private;
    std::unique_ptr<Private> d;
};
} // namespace window_system_lua
