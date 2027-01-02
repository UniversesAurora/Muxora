// SPDX-License-Identifier: MIT
#pragma once
#include "common/system_notifications.hpp"
#include "common/watched_files.hpp"
#include "completion/command_completion.hpp"
#include <window_system/command_registry.hpp>
#include <QObject>
#include <QPointer>
#include <functional>

class QTimer;
namespace window_system {
class QuickWorkspace;
class WindowManager;
}
namespace window_system_lua {
class ScriptHost;
}
namespace muxora {
class UserPreferences;
class AppScriptServices;
class SessionsApi;
class SftpApi;

class AppScriptingSetup final : public QObject {
    Q_OBJECT
  public:
    AppScriptingSetup(window_system::WindowManager *manager, UserPreferences &preferences,
                      ShowNotification notify = {}, QObject *parent = nullptr);
    ~AppScriptingSetup() override;
    void setWorkspace(window_system::QuickWorkspace *workspace);
    void setCompletionSink(std::function<void(CommandCompletion::QueryExternal)> sink);
    [[nodiscard]] SessionsApi *sessions() const;
    [[nodiscard]] SftpApi *sftp() const;
    // Call after application commands and the initial/restored workspace exist.
    void start();
    bool reload();
    bool flushKeybindings();
    bool createConfigurationFile();
    bool openKeybindingsFile();
    [[nodiscard]] QString configurationFilePath() const;
    [[nodiscard]] window_system_lua::ScriptHost *host() const { return host_; }
    [[nodiscard]] AppScriptServices *services() const { return services_; }
  signals:
    void initialized(bool ok, QString error);
    void diagnostic(QString message);

  private:
    void finishLoading(bool ok, const QString &error);
    bool runCommand(const window_system::CommandContext &context);
    bool readScript(QString path, QString &source, QString &error) const;
    void syncTypeDeclarations();
    void report(const QString &message);
    void stageBindings();
    void reloadChangedKeybindings();
    void shutdown();
    QPointer<window_system::WindowManager> manager_;
    UserPreferences &preferences_;
    window_system_lua::ScriptHost *host_;
    AppScriptServices *services_;
    QTimer *saveTimer_;
    WatchedFiles keybindingsFile_;
    quint64 input_ = 0; // The open script input, by its dialog ID.
    QString initializationError_;
    bool started_ = false;
    bool loading_ = false;
    bool shuttingDown_ = false;
};
} // namespace muxora
