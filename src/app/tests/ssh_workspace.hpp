// SPDX-License-Identifier: MIT
#pragma once

#include "page_items.hpp"
#include "session_restore.hpp"
#include "ssh_setup.hpp"
#include "startup_requests.hpp"
#include "terminal_setup.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"
#include "ssh/remote_system.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <memory>
#include <optional>

using namespace Qt::StringLiterals;

namespace muxora {

// One test server and host key shared across the cases of a suite.
class SharedSshServer {
public:
    const QString& hostKeyFile()
    {
        ensureServer();
        return hostKeyFile_;
    }

    SshTestServer& server()
    {
        ensureServer();
        return *server_;
    }

    void resetServer()
    {
        if (!server_)
            return;
        [this] { QTRY_COMPARE(server_->connections(), 0); }();
        server_->reset();
    }

    void shutdown()
    {
        resetServer();
        server_.reset();
        directory_.reset();
        hostKeyFile_.clear();
    }

private:
    void ensureServer()
    {
        if (server_)
            return;
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        hostKeyFile_ = directory_->filePath(u"host_key"_s);
        SshTestServer::Accepts accepts{
            .password = "secret",
            .commands = SshTestServer::Commands::Run,
            .answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
                if (command == remoteSystemCommand())
                    return QByteArray();
                return std::nullopt;
            },
        };
        server_ = std::make_unique<SshTestServer>(hostKeyFile_, accepts);
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QString hostKeyFile_;
    std::unique_ptr<SshTestServer> server_;
};

// A temporary SSH workspace for tests; builds only what each case asks for.
class SshWorkspace {
public:
    explicit SshWorkspace(SharedSshServer& shared) : shared_(shared)
    {
        QVERIFY(directory_.isValid());
    }

    ~SshWorkspace()
    {
        sessions_.reset();
        workspace_.reset();
        manager_.reset();
        shared_.resetServer();
    }

    SshWorkspace(const SshWorkspace&) = delete;
    SshWorkspace& operator=(const SshWorkspace&) = delete;

    // Skips creating an initial workbench window for headless or restoreLayout cases.
    void setHeadless() { withWindow_ = false; }

    [[nodiscard]] QString path() const { return directory_.path(); }
    [[nodiscard]] QString filePath(const QString& name) const { return directory_.filePath(name); }
    SshTestServer& server() { return shared_.server(); }
    const QString& hostKeyFile() { return shared_.hostKeyFile(); }

    void configure(const QByteArray& text)
    {
        QFile file(directory_.filePath(u"config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("IdentityAgent none\n" + text); // The user's keys are not for tests.
        configured_ = true;
    }

    window_system::WindowManager& manager()
    {
        ensureSetup();
        return *manager_;
    }
    window_system::QuickWorkspace& workspace()
    {
        ensureSetup();
        return *workspace_;
    }
    TerminalSetup& terminals()
    {
        ensureSetup();
        return *terminals_;
    }
    SessionRestore& sessions()
    {
        ensureSetup();
        return *sessions_;
    }
    SshSetup& ssh()
    {
        ensureSetup();
        return *ssh_;
    }

    window_system::WindowId windowId()
    {
        ensureSetup();
        if (manager_->model().windowOrder().isEmpty())
            window_ = manager_->createWindow(window_system::WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        else if (!manager_->model().window(window_))
            window_ = manager_->context().window;
        [this] { QTRY_VERIFY(workspace_->window(window_)); }();
        return window_;
    }

    QQuickWindow* view() { return workspace().window(windowId()); }

    window_system::TabId list()
    {
        const window_system::WindowId win = windowId();
        if (list_.isNull() || !manager_->model().tab(list_)) {
            list_ = manager_->addTab(win, {u"Sessions"_s, u"sessions"_s, {}});
            [this] { QTRY_VERIFY(content(list_)); }();
        }
        return list_;
    }

    QQuickItem* content(window_system::TabId tab)
    {
        ensureSetup();
        return workspace_->content(manager_->model().panes(tab).first());
    }

    TerminalPane* terminal(window_system::TabId tab) { return qobject_cast<TerminalPane*>(content(tab)); }

    QString text(window_system::TabId tab)
    {
        TerminalPane* pane = terminal(tab);
        if (!pane)
            return {};
        return pane->session().terminal()->access([](terminal_core::Terminal& term) {
            term.selectAll();
            const QString all = term.selectedText();
            term.clearSelection();
            return all;
        });
    }

    void click(window_system::TabId tab, const QString& name)
    {
        QQuickItem* target = nullptr;
        QTRY_VERIFY((target = itemNamed(content(tab), name)) && target->isVisible());
        clickItem(target);
    }

    // Types over what a field holds.
    void fill(window_system::TabId tab, const QString& name, const QString& value)
    {
        click(tab, name);
        QQuickWindow* win = view();
        QTRY_VERIFY(itemNamed(content(tab), name)->hasActiveFocus());
        QTest::keyClick(win, Qt::Key_A, Qt::ControlModifier);
        type(win, value);
        QTest::keyClick(win, Qt::Key_Return);
    }

    // Accepts the next question once it is there.
    void answer(const QString& value)
    {
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SshQuestionDialog"_s)) && question != answered_);
        QTRY_VERIFY(question->activeFocusItem());
        answered_ = question;
        type(question, value);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s) != answered_ || !answered_);
    }

    void markAnswered(QQuickWindow* question) { answered_ = question; }
    void resetAnswered() { answered_.clear(); }

    static int dialogs()
    {
        int count = 0;
        for (auto* window : QGuiApplication::topLevelWindows())
            count += window->isVisible() && window->objectName().endsWith(u"Dialog"_s);
        return count;
    }

    static QQuickWindow* dialog(const QString& name)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }

    void closePopups() const
    {
        const QQuickWindow* main = (manager_ && workspace_ && !window_.isNull()) ? workspace_->window(window_) : nullptr;
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window != main && window->isVisible())
                window->close();
        }
    }

private:
    void ensureSetup()
    {
        if (manager_)
            return;
        if (!configured_)
            configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server().port()) + "\n");
        manager_ = std::make_unique<window_system::WindowManager>();
        workspace_ = std::make_unique<window_system::QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        SshSetup::declareSettings(manager_->settings());
        terminals_ = new TerminalSetup(*manager_, *workspace_, {}, directory_.filePath(u"user"_s));
        SessionRestore::declareSettings(manager_->settings());
        StartupRequests::declareSettings(manager_->settings());
        sessions_ = std::make_unique<SessionRestore>(*manager_, *workspace_);
        QObject::connect(terminals_, &TerminalSetup::terminalCreated, sessions_.get(), &SessionRestore::follow);
        ssh_ = new SshSetup(*manager_, *workspace_, *terminals_, window_system::QuickWorkspace::engine(),
                            directory_.filePath(u"user"_s), directory_.filePath(u"state"_s), directory_.path());
        workspace_->setContentFactory([this](const window_system::TabOptions& tab, window_system::PaneId pane) {
            if (QQuickItem* local = terminals_->create(tab, pane))
                return local;
            return ssh_->create(tab, pane);
        });
        if (withWindow_) {
            window_ = manager_->createWindow(window_system::WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
            [this] { QTRY_VERIFY(workspace_->window(window_)); }();
        }
    }

    SharedSshServer& shared_;
    QTemporaryDir directory_;
    bool configured_ = false;
    bool withWindow_ = true;
    std::unique_ptr<window_system::WindowManager> manager_;
    std::unique_ptr<window_system::QuickWorkspace> workspace_;
    std::unique_ptr<SessionRestore> sessions_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    QPointer<QQuickWindow> answered_;
    window_system::WindowId window_;
    window_system::TabId list_;
};

} // namespace muxora
