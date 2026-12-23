#pragma once

#include "sessions/ssh_hosts.hpp"
#include "ssh/ssh_target.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>

#include <QObject>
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
    // The directory of the OpenSSH configuration; empty for the user's.
    SshSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, TerminalSetup& terminals,
             QQmlEngine& engine, const QString& directory = {});

    static void declareSettings(window_system::SettingsRegistry& settings);

    // Null for content that has nothing to do with sessions.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);

    [[nodiscard]] const QStringList& hosts() const { return hosts_.names(); }
    // Why hosts may be missing, for the user to read.
    [[nodiscard]] QString problem() const;
    // Opens a terminal in the window the user works with.
    Q_INVOKABLE bool open(const QString& target);
    Q_INVOKABLE void connectQuickly();

signals:
    void hostsChanged();

private:
    struct Question {
        window_system::PaneId pane;
        SshQuestion question;
        std::function<void(std::optional<QStringList>)> reply;
    };
    bool openTab(window_system::WindowId window, const QString& target);
    void ask(Question question);
    void askNext();

    window_system::WindowManager& windows_;
    TerminalSetup& terminals_;
    QQmlEngine& engine_;
    QString directory_;
    SshHosts hosts_;
    std::deque<Question> questions_; // One is shown at a time.
    bool asking_ = false;
};

} // namespace muxora
