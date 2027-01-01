// SPDX-License-Identifier: MIT
#pragma once

#include "files_setup.hpp"
#include "page_items.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"

#include "../../files/local_files.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"
#include "ssh/remote_system.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTest>
#include <memory>
#include <optional>

using namespace Qt::StringLiterals;

namespace muxora {

// One test server and workbench window reused across local file cases, and
// restarted whenever persistent state or server auth was touched.
class FilesWorkspace {
public:
    void prepare()
    {
        if (!directory_) {
            directory_ = std::make_unique<QTemporaryDir>();
            QVERIFY(directory_->isValid());
            QVERIFY(QDir(directory_->path()).mkpath(u"server"_s));
            SshTestServer::Accepts accepts{
                .password = "secret",
                .commands = SshTestServer::Commands::Run,
                .files = directory_->filePath(u"server"_s),
                .posixRename = true,
                .answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
                    if (command == remoteSystemCommand())
                        return QByteArray();
                    return std::nullopt;
                },
            };
            server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
            put(u"config"_s, "IdentityAgent none\nStrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port "
                                 + QByteArray::number(server_->port()) + "\n");
        }
        resetFiles();
        if (!manager_)
            start();
    }

    void finishCase()
    {
        if (!directory_)
            return;
        const bool dirty = !manager_ || !workspace_ || !window()
            || server_->authRequests() > 0
            || !QDir(directory_->filePath(u"state"_s)).isEmpty()
            || QFileInfo::exists(directory_->filePath(u"user"_s))
            || QFileInfo::exists(directory_->filePath(u"known_hosts"_s));
        if (dirty) {
            end();
            [this] { QTRY_COMPARE(server_->connections(), 0); }();
            server_->reset();
            QDir(directory_->filePath(u"state"_s)).removeRecursively();
            QDir(directory_->filePath(u"user"_s)).removeRecursively();
            QFile::remove(directory_->filePath(u"known_hosts"_s));
            return;
        }
        for (auto* other : QGuiApplication::topLevelWindows()) {
            if (other != window() && other->isVisible())
                other->close();
        }
        files_->transfers().pauseAll(false);
        for (const auto& item : files_->transfers().list())
            files_->transfers().cancel(item.id);
        files_->transfers().removeDone();
        for (const window_system::TabId tab : manager_->model().tabs().keys())
            manager_->closeTab(tab);
        for (const window_system::WindowId extra : manager_->model().windowOrder()) {
            if (extra != window_)
                manager_->requestCloseWindow(extra);
        }
        manager_->settings().load({});
        manager_->setStatus(window_, {});
        manager_->resizeWindow(window_, QSize(900, 600));
        QCoreApplication::processEvents();
    }

    void shutdown()
    {
        end();
        if (server_) {
            [this] { QTRY_COMPARE(server_->connections(), 0); }();
            server_.reset();
        }
        directory_.reset();
    }

    void start()
    {
        manager_ = std::make_unique<window_system::WindowManager>();
        workspace_ = std::make_unique<window_system::QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        SshSetup::declareSettings(manager_->settings());
        FilesSetup::declareSettings(manager_->settings());
        auto* terminals = new TerminalSetup(*manager_, *workspace_, {}, {});
        auto* ssh = new SshSetup(*manager_, *workspace_, *terminals, window_system::QuickWorkspace::engine(),
                                 directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
        files_ = new FilesSetup(*manager_, *workspace_, *ssh, window_system::QuickWorkspace::engine(),
                                directory_->filePath(u"state"_s));
        workspace_->setContentFactory([this, ssh](const window_system::TabOptions& tab, window_system::PaneId pane) {
            QQuickItem* created = files_->create(tab, pane);
            return created ? created : ssh->create(tab, pane);
        });
        window_ = manager_->createWindow(window_system::WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        QTRY_VERIFY(window());
    }

    void end()
    {
        workspace_.reset();
        manager_.reset();
        files_ = nullptr;
        window_ = {};
    }

    window_system::TabId show(const QString& place, const QString& folder)
    {
        const window_system::TabId tab = manager_->addTab(window_, {u"Files"_s, u"files"_s,
            FilesPage::stateFor(place, folder.isEmpty() ? FilePath() : LocalFiles::path(directory_->filePath(folder)))});
        [this] { QVERIFY(QTest::qWaitForWindowActive(window())); }();
        itemNamed(content(tab), u"FilesList"_s)->forceActiveFocus();
        return tab;
    }

    window_system::TabId showServer()
    {
        const window_system::TabId tab = show(u"box"_s, {});
        answer();
        [this, tab] { QTRY_VERIFY(file(tab, u"a.txt"_s)); }();
        window()->requestActivate();
        itemNamed(content(tab), u"FilesList"_s)->forceActiveFocus();
        return tab;
    }

    void answer()
    {
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SshQuestionDialog"_s)) && question->activeFocusItem());
        for (const char c : {'s', 'e', 'c', 'r', 'e', 't'})
            QTest::keyClick(question, c);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));
    }

    void put(const QString& name, const QByteArray& bytes)
    {
        QVERIFY(QDir().mkpath(QFileInfo(directory_->filePath(name)).path()));
        QSaveFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
        QVERIFY(file.commit());
    }

    [[nodiscard]] QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    void click(window_system::TabId tab, const QString& name)
    {
        QQuickItem* target = nullptr;
        QTRY_VERIFY((target = itemNamed(content(tab), name)) && target->isVisible());
        clickItem(target);
    }

    static QQuickWindow* dialog(const QString& name)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }

    [[nodiscard]] QString path() const { return directory_->path(); }
    [[nodiscard]] QString filePath(const QString& name) const { return directory_->filePath(name); }
    window_system::WindowManager& manager() { return *manager_; }
    window_system::QuickWorkspace& workspace() { return *workspace_; }
    FilesSetup& files() { return *files_; }
    window_system::WindowId windowId() const { return window_; }
    QQuickWindow* window() const { return workspace_ ? workspace_->window(window_) : nullptr; }

    // Of a tab that has just been opened it takes a moment.
    QQuickItem* content(window_system::TabId tab) const
    {
        const window_system::PaneId pane = manager_->model().panes(tab).first();
        [this, pane] { QTRY_VERIFY(workspace_->content(pane)); }();
        return workspace_->content(pane);
    }

    static FilesPage* page(QQuickItem* item) { return qobject_cast<FilesPage*>(item->property("files").value<QObject*>()); }
    FilesPage* page(window_system::TabId tab) const { return page(content(tab)); }
    int rows(window_system::TabId tab) const { return page(tab)->left()->rowCount(); }
    int row(window_system::TabId tab, const QString& name) const
    {
        const FileBrowser& browser = *page(tab)->left();
        for (int index = 0; index < browser.rowCount(); ++index) {
            if (browser.data(browser.index(index), FileBrowser::NameRole) == name)
                return index;
        }
        return -1;
    }
    bool file(window_system::TabId tab, const QString& name) const { return row(tab, name) >= 0; }

private:
    void resetFiles()
    {
        QDir root(directory_->path());
        // Remove folders that may contain links before their targets.
        if (root.exists(u"here"_s))
            QVERIFY(QDir(root.filePath(u"here"_s)).removeRecursively());
        for (const QFileInfo& entry : root.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            const QString name = entry.fileName();
            if (name == u"host_key"_s || name == u"config"_s || name == u"state"_s)
                continue;
            if (entry.isDir() && !entry.isSymLink())
                QVERIFY(QDir(entry.absoluteFilePath()).removeRecursively());
            else
                QVERIFY(QFile::remove(entry.absoluteFilePath()));
        }
        for (const QString& folder : {u"server/docs"_s, u"here"_s, u"state"_s})
            QVERIFY(root.mkpath(folder));
        put(u"server/a.txt"_s, "from the server");
        put(u"here/b.txt"_s, "from here");
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<window_system::WindowManager> manager_;
    std::unique_ptr<window_system::QuickWorkspace> workspace_;
    FilesSetup* files_ = nullptr;
    window_system::WindowId window_;
};

} // namespace muxora
