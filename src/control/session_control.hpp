#pragma once

#include "sessions/session_catalog.hpp"
#include "terminal/profiles/profile_catalog.hpp"

#include <window_system/window_manager.hpp>

#include <QJsonObject>
#include <QLatin1StringView>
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
class SettingsRegistry;
class WindowManager;
}

namespace muxora {

class TerminalPane;

struct SessionEntry {
    QString reference;
    QString name;
    QString folder = {};  // Separated by "/"; empty at the root.
    QString kind;         // "ssh", "telnet", "raw", "serial", "ssh_config", "local"
    QString address = {}; // Server/device address, or command line for "local".
    bool favorite = false;
    bool defaultLocal = false;
};

[[nodiscard]] QString remoteSessionReference(const window_system::TabOptions& options);
[[nodiscard]] bool allowEditingSshConfig(const window_system::SettingsRegistry& settings);
[[nodiscard]] QStringList protectedSshConfigFiles(const window_system::SettingsRegistry& settings);

[[nodiscard]] QString sessionKind(const SessionTarget& target);
[[nodiscard]] QString sessionFolder(const QList<AppSessionStore::Node>& tree, const QString& sessionId);
[[nodiscard]] QList<SessionEntry> listSessions(const SessionCatalog& catalog, const ProfileCatalog* profiles = nullptr);
[[nodiscard]] inline QList<SessionEntry> listSessions(const SessionCatalog& catalog, const ProfileCatalog& profiles)
{
    return listSessions(catalog, &profiles);
}
[[nodiscard]] QJsonObject sessionEntryToJson(const SessionEntry& entry);
[[nodiscard]] QJsonObject localProfileToJson(const TerminalProfile& profile, bool isDefault,
                                             QLatin1StringView idKey = QLatin1StringView("reference"));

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
[[nodiscard]] std::optional<SshHost> inspectConfiguredHost(const SessionCatalog& catalog,
                                                           const window_system::SettingsRegistry& settings,
                                                           const QString& reference);

[[nodiscard]] QJsonObject sessionToJson(const AppSessionStore::Session& session,
                                        const QString& reference,
                                        const QString& folder,
                                        bool forwardX11,
                                        const SshHost* host = nullptr);
[[nodiscard]] std::optional<QJsonObject> readSessionDetails(const SessionCatalog& catalog,
                                                            const ProfileCatalog* profiles,
                                                            const window_system::SettingsRegistry& settings,
                                                            const QString& reference,
                                                            QString* error);
[[nodiscard]] std::optional<AppSessionStore::Session> parseSessionFields(const QJsonObject& given,
                                                                         const QJsonObject& base,
                                                                         QString* folder,
                                                                         QString* kindOut,
                                                                         QString* error);

bool validateSessionExtras(window_system::WindowManager& windows,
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
                                  AppSessionStore::Session session,
                                  const QString& folder,
                                  QString* error);

struct HostEditResult {
    enum class Outcome : quint8 { Written, AskingUser, Failed };
    Outcome outcome = Outcome::Failed;
    QString error = {};
};
using SaveHostCallback = std::function<HostEditResult(const QString& existingHost, const AppSessionStore::Session& session)>;
using RemoveHostCallback = std::function<HostEditResult(const QString& host)>;

struct SavedSessionResult {
    QString reference;
    bool saved = false;
};

[[nodiscard]] std::optional<SavedSessionResult> createOrUpdateSession(SessionCatalog& catalog,
                                                                      const ProfileCatalog* profiles,
                                                                      window_system::WindowManager& windows,
                                                                      const QString& reference,
                                                                      const QJsonObject& given,
                                                                      const SaveHostCallback& saveHost,
                                                                      QString* error);

struct DeletedSessionResult {
    QString reference;
    bool deleted = false;
    bool restorable = false;
};

[[nodiscard]] std::optional<DeletedSessionResult> removeSessionOrHost(SessionCatalog& catalog,
                                                                      const ProfileCatalog* profiles,
                                                                      const window_system::SettingsRegistry& settings,
                                                                      const QString& reference,
                                                                      const RemoveHostCallback& removeHost,
                                                                      QString* error);

struct PreparedTerminalTab {
    window_system::TabOptions options;
    QString color = {};
    bool takesDirectory = true; // False for Telnet, Raw and Serial.
};

[[nodiscard]] std::optional<PreparedTerminalTab> remoteTerminalTab(const SessionCatalog& catalog,
                                                                   const QString& reference,
                                                                   const QString& directory = {});
[[nodiscard]] const TerminalProfile* findLocalProfile(const ProfileCatalog& profiles, const QString& idOrName);
[[nodiscard]] std::optional<PreparedTerminalTab> localTerminalTab(const ProfileCatalog& profiles,
                                                                  const QString& profileId,
                                                                  const QString& directory = {});
[[nodiscard]] window_system::TabId addTerminalTab(window_system::WindowManager& windows,
                                                  window_system::WindowId window,
                                                  const PreparedTerminalTab& prepared,
                                                  window_system::GroupId group = {});

enum class OpenPlace : quint8 { Tab, Window, Left, Right, Up, Down };

[[nodiscard]] std::optional<OpenPlace> parseOpenPlace(const QString& text, bool allowTopBottom = false, QString* error = nullptr);
[[nodiscard]] std::optional<window_system::CommandContext> resolveOpenContext(
    const window_system::WindowManager& windows,
    const QString& sourceWindow,
    const QString& window,
    const QString& group,
    const QString& tab,
    const QString& pane,
    QString* error);
[[nodiscard]] window_system::PaneId placeTerminalPane(window_system::WindowManager& windows,
                                                      const PreparedTerminalTab& prepared,
                                                      OpenPlace place,
                                                      const window_system::CommandContext& context,
                                                      QString* error);
[[nodiscard]] window_system::PaneId openLocalTerminalPane(const ProfileCatalog& profiles,
                                                          window_system::WindowManager& windows,
                                                          const QString& profileIdOrName,
                                                          OpenPlace place,
                                                          const window_system::CommandContext& context,
                                                          const QString& directory,
                                                          QString* error);

[[nodiscard]] bool isRemoteSessionActive(const TerminalPane& pane);
[[nodiscard]] TerminalPane* remoteSessionPane(const window_system::WindowManager& windows,
                                              const window_system::QuickWorkspace& workspace,
                                              window_system::PaneId pane,
                                              QString* error);
bool disconnectRemoteSession(const window_system::WindowManager& windows,
                             const window_system::QuickWorkspace& workspace,
                             window_system::PaneId pane,
                             bool* disconnected,
                             QString* error);

struct OpenedSessionPane {
    window_system::PaneId pane;
    QString serverReference = {};
};

[[nodiscard]] OpenedSessionPane openSessionPane(const SessionCatalog& catalog,
                                                const ProfileCatalog* profiles,
                                                window_system::WindowManager& windows,
                                                const QString& referenceOrAddress,
                                                OpenPlace place,
                                                const window_system::CommandContext& context,
                                                const QString& directory,
                                                QString* error);
[[nodiscard]] inline OpenedSessionPane openSessionPane(const SessionCatalog& catalog,
                                                       const ProfileCatalog& profiles,
                                                       window_system::WindowManager& windows,
                                                       const QString& referenceOrAddress,
                                                       OpenPlace place,
                                                       const window_system::CommandContext& context,
                                                       const QString& directory,
                                                       QString* error)
{
    return openSessionPane(catalog, &profiles, windows, referenceOrAddress, place, context, directory, error);
}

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

[[nodiscard]] std::optional<QJsonObject> sessionOpenFacts(
    window_system::PaneId paneId,
    const SessionOpenWait::Result& result,
    const window_system::WindowManager& windows,
    const window_system::QuickWorkspace& workspace,
    const std::function<QString(const QUuid&)>& formatId = {});

} // namespace muxora
