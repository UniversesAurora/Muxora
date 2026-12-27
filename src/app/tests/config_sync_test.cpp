// SPDX-License-Identifier: MIT
// What the user is asked when sessions are shared with other programs.
#include "agent_control.hpp"
#include "config_editor.hpp"
#include "config_sync.hpp"
#include "page_items.hpp"
#include "sessions/session_catalog.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class ConfigSyncTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        write(u"config"_s, own_);
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        manager_->settings().addCategory({u"ssh"_s, u"SSH"_s});
        ConfigEditor::declareSettings(manager_->settings());
        ConfigSync::declareSettings(manager_->settings());
        AgentControl::declareSettings(manager_->settings());
        catalog_ = std::make_unique<SessionCatalog>(directory_->filePath(u"user"_s), directory_->path());
        agent_ = std::make_unique<AgentControl>(*manager_, QString::fromUtf8(MUXORA_AGENT_PATH), QStringList(), u"muxora-test"_s);
        sync_ = std::make_unique<ConfigSync>(*manager_, *catalog_, *agent_, directory_->filePath(u"backups"_s));
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(700, 500)});
        QTRY_VERIFY(workspace_->window(window_));
        QString error;
        session_ = catalog_->sessions().add(u"Dev"_s, SshTarget{.host = u"10.0.0.1"_s}, &error);
        QVERIFY2(!session_.isEmpty(), qPrintable(error));
    }
    void cleanup()
    {
        sync_.reset();
        agent_.reset();
        catalog_.reset();
        workspace_.reset();
        manager_.reset();
        directory_.reset();
    }

    void startsAndStops_data()
    {
        QTest::addColumn<bool>("keep");
        QTest::newRow("keep the file") << true;
        QTest::newRow("remove it") << false;
    }
    void startsAndStops()
    {
        QFETCH(bool, keep);
        start();
        QTRY_VERIFY(read(managed_).contains("Host dev\n"));
        QVERIFY(read(u"config"_s).startsWith("# mine\n# Added by Muxora"));
        QCOMPARE(catalog_->hosts().names(), QStringList(u"box"_s)); // It is there as a session.

        want(false);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"StopSyncDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QVERIFY(dialog(u"StopSyncDialog"_s)); // Nothing is chosen yet.
        choose(question, u"file"_s, keep ? 0 : 1);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"StopSyncDialog"_s));
        QCOMPARE(QFile::exists(directory_->filePath(managed_)), keep);
        QCOMPARE(read(u"config"_s) == own_, !keep);
        QVERIFY(catalog_->sessions().sessions().contains(session_));

        const QByteArray left = read(managed_);
        auto after = catalog_->sessions().sessions()[session_];
        std::get<SshTarget>(after.target).port = 2222;
        QString error;
        QVERIFY2(catalog_->sessions().update(catalog_->sessions().sessions()[session_], after, &error), qPrintable(error));
        QTest::qWait(50);
        QCOMPARE(read(managed_), left);
    }

    void cancellingChangesNothing()
    {
        want(true);
        QTRY_VERIFY(dialog(u"StartSyncDialog"_s) && dialog(u"StartSyncDialog"_s)->activeFocusItem());
        QTest::keyClick(dialog(u"StartSyncDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!wanted());
        QCOMPARE(read(u"config"_s), own_);
        QVERIFY(!QFile::exists(directory_->filePath(managed_)));

        start();
        QTRY_VERIFY(QFile::exists(directory_->filePath(managed_)));
        want(false);
        QTRY_VERIFY(dialog(u"StopSyncDialog"_s) && dialog(u"StopSyncDialog"_s)->activeFocusItem());
        QTest::keyClick(dialog(u"StopSyncDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(wanted());
        QTRY_VERIFY(!dialog(u"StopSyncDialog"_s));
        auto after = catalog_->sessions().sessions()[session_];
        std::get<SshTarget>(after.target).port = 2222;
        QString error;
        QVERIFY2(catalog_->sessions().update(catalog_->sessions().sessions()[session_], after, &error), qPrintable(error));
        QTRY_VERIFY(read(managed_).contains("Port 2222")); // It goes on.
    }

    // Such as in settings.json. The answer to the question must not count any more.
    void theSettingIsChangedMeanwhile()
    {
        want(true);
        QTRY_VERIFY(dialog(u"StartSyncDialog"_s));
        want(false);
        QTRY_VERIFY(!dialog(u"StartSyncDialog"_s));
        QVERIFY(!wanted());

        start();
        QTRY_VERIFY(read(managed_).contains("Host dev\n"));
        want(false);
        QTRY_VERIFY(dialog(u"StopSyncDialog"_s));
        want(true);
        QTRY_VERIFY(!dialog(u"StopSyncDialog"_s));
        QVERIFY(wanted());
        QVERIFY(QFile::exists(directory_->filePath(managed_)));
    }

    void tellsWhenOthersDoNotFindTheSessions()
    {
        QFile held(directory_->filePath(u"config"_s)); // Keeps it from being replaced.
        QVERIFY(held.open(QIODevice::ReadOnly));
        start();
        QTRY_VERIFY(message().contains(u"Include muxora/config"_s));
        QVERIFY(wanted());
        QVERIFY(QFile::exists(directory_->filePath(managed_)));
    }

    void sessionsNamedLikeAHost_data()
    {
        QTest::addColumn<int>("choice");
        QTest::addColumn<QByteArray>("alias"); // None: it is left out.
        QTest::newRow("another name") << 0 << QByteArray("dev-2");
        QTest::newRow("left out") << 1 << QByteArray();
        QTest::newRow("instead of the host") << 2 << QByteArray("dev");
    }
    void sessionsNamedLikeAHost()
    {
        QFETCH(int, choice);
        QFETCH(QByteArray, alias);
        write(u"config"_s, own_ + "Host dev\n");
        QTRY_VERIFY(catalog_->hosts().names().contains(u"dev"_s));
        want(true);
        QTRY_VERIFY(dialog(u"StartSyncDialog"_s) && dialog(u"StartSyncDialog"_s)->activeFocusItem());
        choose(dialog(u"StartSyncDialog"_s), session_, choice);
        QTest::keyClick(dialog(u"StartSyncDialog"_s), Qt::Key_Return);
        if (choice == 2) {
            QTRY_VERIFY(dialog(u"HideHostsDialog"_s) && dialog(u"HideHostsDialog"_s)->activeFocusItem());
            QVERIFY(!QFile::exists(directory_->filePath(managed_)));
            QTest::keyClick(dialog(u"HideHostsDialog"_s), Qt::Key_Return);
        }
        QTRY_VERIFY(QFile::exists(directory_->filePath(managed_)));
        QVERIFY(alias.isEmpty() ? !read(managed_).contains("Host ") : read(managed_).contains("Host " + alias + '\n'));
    }

    void asksWhatHoldsAfterAConflict()
    {
        start();
        QTRY_VERIFY(read(managed_).contains("Host dev\n"));
        sync_.reset(); // Both sides change while Muxora does not run.
        write(managed_, read(managed_).replace("HostName 10.0.0.1", "HostName 10.0.0.2"));
        auto after = catalog_->sessions().sessions()[session_];
        std::get<SshTarget>(after.target).host = u"10.0.0.3"_s;
        QString error;
        QVERIFY2(catalog_->sessions().update(catalog_->sessions().sessions()[session_], after, &error), qPrintable(error));

        sync_ = std::make_unique<ConfigSync>(*manager_, *catalog_, *agent_, directory_->filePath(u"backups"_s));
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SyncConflictsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QVERIFY(dialog(u"SyncConflictsDialog"_s)); // Nothing is chosen yet.
        choose(question, session_ + u" HostName"_s, 0);
        // That was meant for this value and no other.
        write(managed_, read(managed_).replace("HostName 10.0.0.2", "HostName 10.0.0.4"));
        const QPointer<QQuickWindow> first = question;
        QTRY_VERIFY(!first && (question = dialog(u"SyncConflictsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QVERIFY(dialog(u"SyncConflictsDialog"_s));
        choose(question, session_ + u" HostName"_s, 0);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(std::get<SshTarget>(catalog_->sessions().sessions()[session_].target).host, u"10.0.0.4"_s);
        QTRY_VERIFY(!dialog(u"SyncConflictsDialog"_s));
    }

private:
    void start()
    {
        want(true);
        QTRY_VERIFY(dialog(u"StartSyncDialog"_s) && dialog(u"StartSyncDialog"_s)->activeFocusItem());
        QTest::keyClick(dialog(u"StartSyncDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"StartSyncDialog"_s));
    }
    void want(bool on) { QVERIFY(manager_->settings().setValue(u"ssh.config.syncAppSessions"_s, on)); }
    bool wanted() const { return ConfigSync::wanted(manager_->settings()); }
    // With the keyboard, whatever is chosen now.
    static void choose(QQuickWindow* window, const QString& field, int index)
    {
        auto* box = itemNamed(window->contentItem(), field);
        QVERIFY(box);
        box->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        if (box->property("currentIndex").toInt() < 0)
            QTest::keyClick(window, Qt::Key_Down);
        for (int i = 0; i < index; ++i)
            QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(box->property("currentIndex").toInt(), index);
    }
    QString message() const
    {
        const auto* text = itemNamed(workspace_->window(window_)->contentItem(), u"StatusPart/message"_s);
        return text ? text->property("text").toString() : QString();
    }
    static QQuickWindow* dialog(const QString& name)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }
    void write(const QString& name, const QByteArray& text)
    {
        QFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }
    QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    const QByteArray own_ = "# mine\nHost box\n  User me\n";
    const QString managed_ = u"muxora/config"_s;
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<SessionCatalog> catalog_;
    std::unique_ptr<AgentControl> agent_;
    std::unique_ptr<ConfigSync> sync_;
    WindowId window_;
    QString session_;
};

QTEST_MAIN(ConfigSyncTest)
#include "config_sync_test.moc"
