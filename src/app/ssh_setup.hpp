#pragma once

#include "sessions/host_settings.hpp"
#include "sessions/login_secrets.hpp"
#include "sessions/ssh_hosts.hpp"
#include "sessions/tunnels.hpp"
#include "ssh/ssh_target.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>

#include <QObject>
#include <QPointer>
#include <QSet>
#include <deque>

class QQmlEngine;

namespace muxora {

class TerminalSetup;

// Shells on servers in the workspace: their terminals, the list of sessions,
// quick connect, and the questions while logging in.
class SshSetup final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList hosts READ hosts NOTIFY hostsChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY hostsChanged)

public:
    // `directory` is that of the OpenSSH configuration; empty for the user's.
    SshSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, TerminalSetup& terminals,
             QQmlEngine& engine, const QString& userDirectory, const QString& directory = {});

    static void declareSettings(window_system::SettingsRegistry& settings);

    // Null for content that has nothing to do with sessions.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);

    [[nodiscard]] const QStringList& hosts() const { return hosts_.names(); }
    // Why hosts may be missing, for the user to read.
    [[nodiscard]] QString problem() const;
    [[nodiscard]] Tunnels& tunnels() { return tunnels_; }
    // Opens a terminal in the window the user works with.
    Q_INVOKABLE bool open(const QString& target);
    Q_INVOKABLE void connectQuickly();

signals:
    void hostsChanged();

private:
    struct Question {
        window_system::PaneId pane; // None: that of a tunnel.
        QString tunnel;
        SshQuestion question;
        SshReply reply;
        std::shared_ptr<LoginSecrets::Held> held; // By the terminal or the tunnel.
    };
    bool openTab(window_system::WindowId window, const QString& target);
    // Called on the thread that logs in.
    static void askLater(const QPointer<SshSetup>& self, Question question);
    void ask(Question question);
    void reportHostSettings();
    [[nodiscard]] bool mayRetry(const QString& host, int attempt) const;
    // Null once nobody waits for the answer.
    [[nodiscard]] window_system::WindowId windowFor(const Question& question) const;
    // Whether the answer is known.
    bool answers(const Question& question);
    // To tell what the server makes of the answer.
    std::function<void(bool right)> judge(const QString& secret, const QString& text, bool remember);
    void askNext();

    window_system::WindowManager& windows_;
    TerminalSetup& terminals_;
    QQmlEngine& engine_;
    QString directory_;
    SshHosts hosts_;
    HostSettings hostSettings_;
    QSet<QString> listed_; // Ever.
    LoginSecrets secrets_;
    QHash<QString, std::shared_ptr<LoginSecrets::Held>> tunnelSecrets_;
    Tunnels tunnels_;
    std::deque<Question> questions_; // One is shown at a time.
    bool asking_ = false;
};

} // namespace muxora
