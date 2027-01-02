#pragma once

#include "config_editor.hpp"
#include "device_connections.hpp"
#include "remote_systems.hpp"
#include "sessions/login_secrets.hpp"
#include "sessions/recent_servers.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/tunnels.hpp"
#include "ssh/remote_completion.hpp"
#include "ssh/server_files.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "table_state.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_autocomplete.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>

#include <QObject>
#include <QPointer>
#include <deque>

class QQmlEngine;

namespace muxora {

class AgentControl;
class FileSystem;
class SshConnection;
class TerminalAutocomplete;
class TerminalPane;
class TerminalSetup;

// Shells on servers in the workspace: their terminals, the list of sessions,
// quick connect, and the questions while logging in. What is reached without
// SSH is opened here too, by DeviceConnections.
class SshSetup final : public QObject {
    Q_OBJECT

public:
    // `directory` is that of the OpenSSH configuration; empty for the user's.
    SshSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, TerminalSetup& terminals,
             QQmlEngine& engine, const QString& userDirectory, const QString& stateDirectory, const QString& directory = {},
             AgentControl* agent = nullptr);
    ~SshSetup() override;

    static void declareSettings(window_system::SettingsRegistry& settings);

    // Null for content that has nothing to do with sessions.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);

    [[nodiscard]] SessionCatalog& catalog() { return catalog_; }
    [[nodiscard]] ConfigEditor& configEditor() { return configEditor_; }
    // Where files go before something is written to them.
    [[nodiscard]] QString configBackups() const { return stateDirectory_ + u"/ssh-config-backups"; }
    [[nodiscard]] Tunnels& tunnels() { return tunnels_; }
    void remember(const QString& reference); // Among the recent ones, if the user wants that.
    // Opens a terminal in the window the user works with. For references see
    // SessionCatalog.
    // `directory`: where its shell starts, when it is known.
    bool open(const QString& reference, const QString& directory = {});
    bool openIn(window_system::WindowId window, const QString& reference, const QString& directory = {});
    bool openSettings(window_system::WindowId window, const QString& reference, window_system::GroupId group = {});
    // Only those that are reached with SSH.
    [[nodiscard]] bool hasFiles(const QString& reference) const;
    // The files of the server; null when there are none by this reference.
    [[nodiscard]] std::shared_ptr<FilePlace> files(const QString& reference);
    // What the user is asked now before the files of this server can be reached; empty when nothing.
    [[nodiscard]] QString filesQuestion(const QString& reference) const;
    // The same for the login of a terminal.
    [[nodiscard]] QString terminalQuestion(window_system::PaneId pane) const;
    // Already-open SFTP file system for this server, or null without opening one.
    [[nodiscard]] std::shared_ptr<FileSystem> existingFiles(const QString& reference) const;
    void setAutocomplete(TerminalAutocomplete* autocomplete);
    // By which reference a terminal knows its server; empty for one of this computer.
    [[nodiscard]] static QString serverOf(const window_system::TabOptions& terminal);
    // Saved SSH login credentials whose stored host and port match the active connection.
    [[nodiscard]] static QList<TerminalAutocomplete::SavedCredential> savedCredentialsForHost(
        const QStringList& secretNames, const QString& hostKey, int port, const QString& currentUser);
    [[nodiscard]] static bool credentialMatchesHost(const QString& secretName, const QString& hostKey, int port);
    // First pane in any tab whose content has the given type, including inactive panes.
    [[nodiscard]] static window_system::PaneId findContentPane(const window_system::WindowManager& windows, QStringView contentType);
    // Formats dropped files (remote SFTP entries or local URLs) for an SSH POSIX shell.
    [[nodiscard]] static TerminalPane::DropResult formatDroppedFiles(const QMimeData& mime);
    // Which system a server ran when it was last asked, as "ubuntu"; empty when not known.
    [[nodiscard]] QString systemOf(const QString& reference) const { return systems_.of(reference); }
    // Whether to connect again when the network fails, and how often; 0: always.
    [[nodiscard]] std::pair<bool, int> retries() const;
    // Commands that open the servers used last, the latest first.
    [[nodiscard]] QStringList creationMenu() const;
    [[nodiscard]] bool mayClose();

signals:
    void creationCommandsChanged();
    // The login of this terminal goes on once the user has answered, or
    // somebody else has logged in.
    void loginWaits(window_system::PaneId pane);
    void filesAsk(const QString& reference); // Now there is a filesQuestion().
    void systemChanged(const QString& reference);
    void recentChanged();
    void sessionsSortOrderChanged(const QString& order);

private:
    struct Question {
        window_system::PaneId pane; // None: not for a terminal.
        QString tunnel;
        SshQuestion question;
        SshReply reply;
        std::shared_ptr<LoginSecrets::Held> held; // By the terminal or the tunnel.
        bool onlyKnown = false; // No for an answer rather than ask the user.
        quint64 loginId = 0; // Of a terminal attempt; skipped when <= skipThrough_.
        QString files;       // Of which server they are for, if they are.
    };
    // Those used last that are still there.
    [[nodiscard]] QStringList recentServers() const;
    void setSessionsSortOrder(const QString& order);
    void offerRecent();
    [[nodiscard]] QString symbolOf(const QString& reference, const SessionCatalog::Server& server) const;
    void connectQuickly(window_system::WindowId window);
    void connectToPort(window_system::WindowId window, const QString& port); // Asks for its speed.
    [[nodiscard]] ServerFiles::Server filesOf(const SessionCatalog::Server& server) const;
    void refreshPlaces();
    // Called on the thread that logs in.
    static void askLater(const QPointer<SshSetup>& self, Question question);
    void ask(Question question);
    void reportProblems();
    void setUpX11();
    void findSystem(const QString& reference, const std::shared_ptr<SshConnection>& connection);
    void changeSystems(const std::function<QString(const QString& reference)>& changed);
    void forgetSystems(); // Of servers that are gone.
    // What refers to a host by its name.
    void hostRenamed(const QString& from, const QString& to);
    [[nodiscard]] bool mayRetry(const QString& reference, int attempt) const;
    // Null when its terminal is gone.
    [[nodiscard]] window_system::WindowId windowFor(const Question& question) const;
    // Whether the answer is known.
    bool answers(const Question& question);
    // To tell what the server makes of the answer.
    std::function<void(bool right)> judge(const QString& secret, const QString& text);
    // Scope shared by "Skip all" button visibility, queued questions, and late arrivals.
    [[nodiscard]] static bool isTerminalLogin(const Question& question) { return question.loginId != 0; }
    [[nodiscard]] bool isSkipped(const Question& question) const;
    void handleSkipped(const Question& question);
    [[nodiscard]] bool hasOtherLogins(const Question& current) const;
    void skipAll();
    void askNext();
    void loginOver(const std::stop_token& login);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    TerminalSetup& terminals_;
    QQmlEngine& engine_;
    QString stateDirectory_;
    SharedTableState tunnelsTable_;
    SharedTableState keysTable_;
    SessionCatalog catalog_;
    ConfigEditor configEditor_;
    RecentServers recent_;
    QString sessionsSortOrder_;
    RemoteSystems systems_;
    QStringList recentCommands_;
    LoginSecrets secrets_;
    QHash<QString, std::shared_ptr<LoginSecrets::Held>> tunnelSecrets_;
    Tunnels tunnels_;
    DeviceConnections* devices_;
    std::deque<Question> questions_; // One is shown at a time.
    // The login that asks has the turn until it is over: it may ask again,
    // after a wrong password for one.
    struct Turn {
        std::stop_token login;
        quint64 dialog = 0; // None: the user has answered.
        window_system::PaneId pane;
        QString files;
        QString title;
    };
    std::optional<Turn> turn_;
    std::optional<std::stop_callback<std::function<void()>>> turnEnds_;
    quint64 nextLogin_ = 0;
    quint64 skipThrough_ = 0;
    struct ActiveSshPane {
        window_system::PaneId pane;
        std::shared_ptr<std::function<std::shared_ptr<SshConnection>()>> connection;
        std::shared_ptr<std::function<QString()>> server;
        std::shared_ptr<std::function<std::optional<SshShellTransport::Endpoint>()>> endpoint;
        std::shared_ptr<QString> lastServer;
        std::shared_ptr<bool> skipNext;
    };

    QHash<QString, std::weak_ptr<ServerFiles>> places_;
    QHash<TerminalPane*, ActiveSshPane> sshPanes_;
    QPointer<AgentControl> agent_;
    TerminalAutocomplete* autocomplete_ = nullptr;
    std::shared_ptr<RemoteCompletion::Refusals> completionRefusals_;
    std::unique_ptr<RemoteCompletion> remoteCompletion_;
};

} // namespace muxora
