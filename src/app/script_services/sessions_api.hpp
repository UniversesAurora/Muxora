// SPDX-License-Identifier: MIT
#pragma once

#include "control/session_control.hpp"

#include <lua_runtime/script_runtime.hpp>
#include <QObject>
#include <functional>
#include <memory>

namespace muxora {

struct SessionServiceSources {
    SessionCatalog *catalog = nullptr;
    ProfileCatalog *profiles = nullptr;
    SaveHostCallback saveHost = {};
    RemoveHostCallback removeHost = {};
    std::function<void(const QString &)> rememberServer = {};
};

class SessionsApi final : public QObject {
    Q_OBJECT

  public:
    explicit SessionsApi(window_system::WindowManager &manager, QObject *parent = nullptr);
    ~SessionsApi() override;

    void setWorkspace(window_system::QuickWorkspace *workspace);
    void setSources(SessionServiceSources sources);
    void setRuntime(lua_runtime::ScriptRuntime *runtime);
    void terminalCreated(TerminalPane *terminal, window_system::PaneId pane);
    void loginWaits(window_system::PaneId pane);

    lua_runtime::ScriptResult invoke(const QString &method, QVariantList args, const QVariantMap &context);
    void stop();
    void reset();
    [[nodiscard]] int activeCount() const;

  signals:
    void eventPublished(QString name, QVariant payload, QVariantMap context);

  private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace muxora
