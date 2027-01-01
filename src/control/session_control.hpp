#pragma once

#include "sessions/session_catalog.hpp"
#include "terminal/profiles/profile_catalog.hpp"

#include <window_system/window_manager.hpp>

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <chrono>
#include <functional>
#include <optional>

namespace window_system {
struct CommandContext;
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class TerminalPane;

struct SessionEntry {
    QString reference;
    QString name;
    QString folder = {}; // Separated by "/"; empty at the root.
    QString kind;        // "ssh", "telnet", "raw", "serial", "ssh_config", "local"
    QString address = {}; // Server/device address, or command line for "local".
    bool favorite = false;
    bool defaultLocal = false;
};

[[nodiscard]] QString sessionKind(const SessionTarget& target);
[[nodiscard]] QString sessionFolder(const QList<AppSessionStore::Node>& tree, const QString& sessionId);
[[nodiscard]] QList<SessionEntry> listSessions(const SessionCatalog& catalog, const ProfileCatalog& profiles);

// An OpenSSH host as a Session (name, SshTarget, own options, icon, color,
// favorite, settings) plus what comes from the configuration as a whole.
struct SshHost {
    AppSessionStore::Session session;
    QString address;
    QString file = {};
    bool readOnly = false;
    bool forwardX11 = false;
    QStringList otherOptions = {};
};

[[nodiscard]] std::optional<SshHost> inspectSshHost(const SessionCatalog& catalog,
                                                    const QStringList& protectedPatterns,
                                                    bool allowEditing,
                                                    const QString& alias);

bool validateSessionExtras(window_system::WindowManager& windows,
                           const QStringList& allowedIcons,
                           bool allowsSshCategory,
                           bool allowsRemoteTerminalType,
                           const QString& icon,
                           const QString& color,
                           QJsonObject& settings,
                           QString* error);

// Empty `session.id` creates a new session; returns its "session:<id>"
// reference, or empty with an English diagnostic in `error`.
[[nodiscard]] QString saveSession(SessionCatalog& catalog,
                                  window_system::WindowManager& windows,
                                  const QStringList& allowedIcons,
                                  AppSessionStore::Session session,
                                  const QString& folder,
                                  QString* error);

struct PreparedTerminalTab {
    window_system::TabOptions options;
    QString color = {};
    bool takesDirectory = true; // False for Telnet, Raw and Serial.
};

[[nodiscard]] std::optional<PreparedTerminalTab> remoteTerminalTab(const SessionCatalog& catalog,
                                                                   const QString& reference,
                                                                   const QString& directory = {});
[[nodiscard]] std::optional<PreparedTerminalTab> localTerminalTab(const ProfileCatalog& profiles,
                                                                  const QString& profileId,
                                                                  const QString& directory = {});
[[nodiscard]] window_system::TabId addTerminalTab(window_system::WindowManager& windows,
                                                  window_system::WindowId window,
                                                  const PreparedTerminalTab& prepared,
                                                  window_system::GroupId group = {});

enum class OpenPlace : quint8 { Tab, Window, Left, Right, Up, Down };

struct OpenedSessionPane {
    window_system::PaneId pane;
    QString serverReference = {};
};

[[nodiscard]] OpenedSessionPane openSessionPane(const SessionCatalog& catalog,
                                                const ProfileCatalog& profiles,
                                                window_system::WindowManager& windows,
                                                const QString& referenceOrAddress,
                                                OpenPlace place,
                                                const window_system::CommandContext& context,
                                                const QString& directory,
                                                QString* error);

// Waits until a newly opened terminal pane connects, fails, asks the user to
// log in, closes, or reaches its time limit.
class SessionOpenWait final : public QObject {
    Q_OBJECT

public:
    enum class End : quint8 { Connected, WaitingForLogin, Failed, Closed, Time };
    struct Result {
        End end = End::Time;
        QString error = {};
    };

    SessionOpenWait(window_system::PaneId pane,
                    const window_system::WindowManager& windows,
                    const window_system::QuickWorkspace& workspace,
                    std::chrono::milliseconds time,
                    std::function<void(const Result&)> over,
                    QObject* parent);

    void attach(TerminalPane& terminal);
    void loginWaits(window_system::PaneId pane);

private:
    void later(const Result& result);
    void tryStart();
    void finish(const Result& result);

    window_system::PaneId paneId_;
    const window_system::WindowManager& windows_;
    QPointer<TerminalPane> pane_;
    std::function<void(const Result&)> over_;
    QTimer timer_;
};

} // namespace muxora
