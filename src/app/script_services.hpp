// SPDX-License-Identifier: MIT
#pragma once
#include "common/system_notifications.hpp"
#include "completion/command_completion.hpp"
#include <lua_runtime/script_runtime.hpp>
#include <QObject>
#include <functional>
#include <memory>

namespace window_system {
class QuickWorkspace;
class WindowManager;
}
namespace muxora {

class SessionsApi;
class SftpApi;

// Application effects stay outside the reusable Lua/window modules. External
// applications are detached; Muxora never terminates them during reload/exit.
class AppScriptServices final : public QObject {
    Q_OBJECT
  public:
    explicit AppScriptServices(window_system::WindowManager *manager, ShowNotification notify = {}, QObject *parent = nullptr);
    ~AppScriptServices() override;
    void attach(lua_runtime::ScriptRuntime *runtime, QString userDirectory = {});
    lua_runtime::ScriptResult invoke(const QString& method, QVariantList args, const QVariantMap& context);
    void setWorkspace(window_system::QuickWorkspace *workspace);
    void setCompletionSink(std::function<void(CommandCompletion::QueryExternal)> sink);
    [[nodiscard]] SessionsApi *sessions() const;
    [[nodiscard]] SftpApi *sftp() const;
    void stop();
    void reset();
    [[nodiscard]] bool hasActiveOperations() const;
    [[nodiscard]] int pendingLaunchCount() const;
    [[nodiscard]] int activeWatchCount() const;
    [[nodiscard]] int pendingHttpCount() const;
    [[nodiscard]] int runningProcessCount() const;
  signals:
    void launchCompleted(QString request, qint64 pid, QString error);
    void eventPublished(QString name, QVariant payload, QVariantMap context = {});
    void scriptError(QString message);
    void launchRequested(quint64 request, quint64 generation, QString program, QStringList arguments,
                         QString directory);

  private:
    struct Private;
    std::unique_ptr<Private> d;
};
} // namespace muxora
