// SPDX-License-Identifier: MIT
// Quick connect, startup command-line requests, session restore throttling,
// login prompt queuing, and Skip All. Nothing here may copy: the clipboard is
// the user's.
#include "ssh_workspace.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <atomic>
#include <thread>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class SessionRestoreTest : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { shared_.shutdown(); }

    void connectsToWhatIsTyped()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.manager().execute(u"ssh.connect"_s));
        QQuickWindow* connect = nullptr;
        QTRY_VERIFY((connect = picker(u"ConnectPicker"_s)));
        type(connect, u"a b"_s);
        QTest::keyClick(connect, Qt::Key_Return);
        QVERIFY(picker(u"ConnectPicker"_s)); // That is no address.
        QTest::keyClick(connect, Qt::Key_A, Qt::ControlModifier);
        type(connect, u"you@127.0.0.1:%1"_s.arg(ws.server().port()));
        QTest::keyClick(connect, Qt::Key_Return);
        ws.answer({});
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QVERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s)->title().contains(u"you@127.0.0.1"_s));
        ws.answer(u"secret"_s);
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
    }

    // In the order given, also those that are hidden behind the last one.
    void opensWhatTheCommandLineNames()
    {
        SshWorkspace ws(shared_);
        const QByteArray port = QByteArray::number(ws.server().port());
        ws.configure("StrictHostKeyChecking no\nHost box other\n  HostName 127.0.0.1\n  User me\n  Port " + port + "\n");
        const WindowId firstWindow = ws.windowId();
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"other"_s));
        StartupRequests requests(ws.manager(), ws.terminals(), ws.ssh(), ws.sessions());
        using Kind = StartupOptions::Request::Kind;
        StartupOptions options;
        options.requests = {{Kind::Server, u"other"_s}, {Kind::Terminal, u"none"_s}, {Kind::Server, u"box"_s}};
        options.newWindow = true;
        requests.open(options);
        ws.answer(u"secret"_s);
        const WindowId opened = ws.manager().context().window;
        QVERIFY(opened != firstWindow);
        const auto& model = ws.manager().model();
        const auto tabs = model.group(model.groupForTab(ws.manager().context(opened).tab))->tabs;
        QCOMPARE(tabs.size(), 2);
        QCOMPARE(model.tab(tabs[0])->title, u"other"_s);
        QCOMPARE(model.tab(tabs[1])->title, u"box"_s);
        for (const TabId tab : tabs)
            QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
    }

    void restoresAsTheCommandLineSays_data()
    {
        QTest::addColumn<bool>("opens");
        QTest::addColumn<QString>("setting");
        QTest::addColumn<bool>("withRequests");
        QTest::addColumn<std::optional<bool>>("told");
        QTest::addColumn<bool>("restores");
        QTest::newRow("as usual") << false << u"reconnect"_s << false << std::optional<bool>() << true;
        QTest::newRow("never") << false << u"none"_s << true << std::optional<bool>() << false;
        QTest::newRow("with a server") << true << u"reconnect"_s << true << std::optional<bool>() << true;
        QTest::newRow("not with a server") << true << u"reconnect"_s << false << std::optional<bool>() << false;
        QTest::newRow("never, also with a server") << true << u"none"_s << true << std::optional<bool>() << false;
        QTest::newRow("told to") << true << u"none"_s << false << std::optional(true) << true;
        QTest::newRow("told not to") << true << u"reconnect"_s << true << std::optional(false) << false;
    }
    void restoresAsTheCommandLineSays()
    {
        QFETCH(bool, opens);
        QFETCH(QString, setting);
        QFETCH(bool, withRequests);
        QFETCH(std::optional<bool>, told);
        SshWorkspace ws(shared_);
        ws.setHeadless();
        ws.manager().settings().setValue(u"workbench.restoreSessions"_s, setting);
        ws.manager().settings().setValue(u"workbench.restoreSessionsWithRequests"_s, withRequests);
        StartupOptions options;
        options.restore = told;
        if (opens)
            options.requests = {{StartupOptions::Request::Kind::Server, u"box"_s}};
        QTEST(StartupRequests(ws.manager(), ws.terminals(), ws.ssh(), ws.sessions()).restores(options), "restores");
    }

    // Enter takes the best match, and never the start of another address.
    void findsWhatWasUsedLast()
    {
        QTcpServer silent; // Whatever the name: no login asks anything.
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        const QByteArray all = "Host *\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n";
        SshWorkspace ws(shared_);
        ws.configure("Host box\n" + all);
        const auto connectTo = [&](const QString& text) {
            QVERIFY(ws.manager().execute(u"ssh.connect"_s));
            QTRY_VERIFY(picker(u"ConnectPicker"_s));
            type(picker(u"ConnectPicker"_s), text);
            QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Return);
            QTRY_VERIFY(!picker(u"ConnectPicker"_s));
        };
        const auto reference = [&] { return SshSetup::serverOf(ws.manager().paneOptions(ws.manager().context().pane)); };
        QVERIFY(ws.ssh().creationMenu().isEmpty());
        connectTo(u"10.0.0.15"_s);
        QCOMPARE(reference(), u"10.0.0.15"_s);
        connectTo(u"10.0.0.1"_s);
        QCOMPARE(reference(), u"10.0.0.1"_s);
        connectTo(u"0.15"_s);
        QCOMPARE(reference(), u"10.0.0.15"_s);
        connectTo(u"bo"_s);
        QCOMPARE(reference(), SessionCatalog::hostReference(u"box"_s));
        QCOMPARE(ws.ssh().creationMenu().size(), 3);
        QCOMPARE(ws.manager().commands().find(ws.ssh().creationMenu().first())->title, u"Connect to box"_s);

        ws.configure("Host other\n" + all); // Deleted: the name could mean another server now.
        QTRY_COMPARE(ws.ssh().creationMenu().size(), 2);
        QVERIFY(ws.manager().execute(ws.ssh().creationMenu().at(1)));
        QCOMPARE(reference(), u"10.0.0.1"_s);
        QVERIFY(ws.manager().execute(u"ssh.clearRecentServers"_s));
        QVERIFY(ws.ssh().creationMenu().isEmpty());
    }

    void staysAfterACancelledLogin()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QTest::keyClick(SshWorkspace::dialog(u"SshQuestionDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!ws.terminal(tab)->session().running());
        QTRY_VERIFY(ws.text(tab).contains(u"Enter"_s));
        QTest::keyClick(ws.view(), Qt::Key_Return);
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
    }

    void trustsNewServersWithoutAskingWhenTold()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.ssh().open(u"box"_s));
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QVERIFY(itemNamed(SshWorkspace::dialog(u"SshQuestionDialog"_s)->contentItem(), u"0"_s)); // For the password.
        QVERIFY(QFile::exists(ws.filePath(u"known_hosts"_s)));
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(ws.manager().context().tab).contains(u"size "_s));
    }

    void connectsAfterARestart_data()
    {
        QTest::addColumn<bool>("byItself");
        QTest::newRow("by itself") << true;
        QTest::newRow("when the user wants") << false;
    }
    // Also the terminals that nobody sees.
    void connectsAfterARestart()
    {
        QFETCH(bool, byItself);
        SshWorkspace ws(shared_);
        ws.setHeadless();
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"workbench.restoreSessions"_s, byItself ? u"reconnect"_s : u"layout"_s));
        QVERIFY(ws.manager().settings().setValue(u"ssh.restore.maxConcurrent"_s, 1)); // So what is shown asks.
        const QVariantMap box{{u"target"_s, u"box"_s}};
        WindowManager before;
        const WindowId window = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        QVariantMap inside = box;
        inside.insert(TerminalSetup::directoryKey, u"/srv/www"_s);
        const TabId hidden = before.addTab(window, {u"box"_s, u"terminal.ssh"_s, inside});
        const TabId shown = before.addTab(window, {u"box"_s, u"terminal.ssh"_s, box});
        connect(&ws.ssh(), &SshSetup::loginWaits, &ws.sessions(), &SessionRestore::loginWaits);
        ws.sessions().during([&] { QVERIFY(ws.manager().restoreLayout(before.saveLayout()).ok); });
        if (!byItself) {
            QTRY_VERIFY(ws.text(shown).contains(u"Enter"_s));
            QVERIFY(ws.text(hidden).contains(u"Enter"_s));
            QVERIFY(ws.manager().execute(u"terminal.restartEnded"_s));
        }
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(shown).contains(u"size "_s));
        QTRY_VERIFY(ws.text(hidden).contains(u"size "_s));
        QVERIFY(ws.text(hidden).contains(u"/srv/www"_s)); // In the command, which the server shows.
        QVERIFY(!ws.text(shown).contains(u"/srv/www"_s));
        QCOMPARE(ws.manager().context().tab, shown);
        QCOMPARE(ws.server().logins(), 1);
        QVERIFY(ws.manager().execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(ws.server().connections(), 0);
        QVERIFY(ws.text(hidden).contains(u"Disconnected"_s));
    }

    // Terminals for which others log in, or for which the user has to, do not
    // keep the rest from connecting. What the user ends does not start later.
    void connectsSomeAtATime()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        SshWorkspace ws(shared_);
        ws.setHeadless();
        ws.configure("Host box\n  Port " + QByteArray::number(ws.server().port()) + "\nHost silent*\n  Port "
                     + QByteArray::number(silent.serverPort()) + "\nHost *\n  HostName 127.0.0.1\n  User me\n");
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"ssh.restore.maxConcurrent"_s, 1));
        WindowManager before;
        const WindowId window = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        const auto add = [&](const QString& target) { return before.addTab(window, {target, u"terminal.ssh"_s, {{u"target"_s, target}}}); };
        const TabId last = add(u"silent2"_s);
        const TabId third = add(u"silent"_s);
        const TabId second = add(u"box"_s);
        const TabId shown = add(u"box"_s);
        connect(&ws.ssh(), &SshSetup::loginWaits, &ws.sessions(), &SessionRestore::loginWaits);
        ws.sessions().during([&] { QVERIFY(ws.manager().restoreLayout(before.saveLayout()).ok); });
        QTRY_VERIFY(ws.terminal(third) && ws.terminal(third)->session().running());
        QVERIFY(ws.terminal(shown)->session().running() && ws.terminal(second)->session().running());
        QVERIFY(ws.terminal(last)->session().waiting());
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));

        QVERIFY(ws.manager().execute(u"terminal.disconnectAll"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QVERIFY(ws.manager().activateTab(last));
        QTRY_VERIFY(!ws.content(last)->size().isEmpty());
        for (const TabId tab : {shown, second, third, last}) {
            QVERIFY(!ws.terminal(tab)->session().running());
            QVERIFY(ws.text(tab).contains(u"Disconnected"_s));
        }
    }

    // One login at a time, until it is over.
    void asksInTurn_data()
    {
        QTest::addColumn<bool>("closed");
        QTest::newRow("closed") << true;
        QTest::newRow("disconnected") << false;
    }
    void asksInTurn()
    {
        QFETCH(bool, closed);
        SshWorkspace ws(shared_);
        QVERIFY(ws.ssh().open(u"box"_s));
        ws.answer({});
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        const TabId first = ws.manager().context().tab;
        QSet<PaneId> waiting;
        connect(&ws.ssh(), &SshSetup::loginWaits, &ws.ssh(), [&](PaneId pane) { waiting.insert(pane); });
        QVERIFY(ws.ssh().open(u"you@box"_s)); // Another login.
        const TabId second = ws.manager().context().tab;
        const PaneId secondPane = ws.manager().model().panes(second).first();
        QTRY_VERIFY(ws.text(second).contains(u"127.0.0.1"_s));
        QTRY_VERIFY(waiting.contains(secondPane));
        QCoreApplication::processEvents();
        QCOMPARE(SshWorkspace::dialogs(), 1);
        const QString title = SshWorkspace::dialog(u"SshQuestionDialog"_s)->title();
        ws.answer(u"wrong"_s);
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QCOMPARE(SshWorkspace::dialog(u"SshQuestionDialog"_s)->title(), title);
        ws.markAnswered(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QVERIFY(closed ? ws.manager().closeTab(first) : ws.manager().execute(u"terminal.disconnect"_s));
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(second).contains(u"size "_s));
        QCOMPARE(ws.server().logins(), 1);
    }

    // Prevents terminal.restartEnded from appearing enabled when no terminal has ended.
    void restartEndedEnabledOnlyWhenATerminalHasEnded()
    {
        SshWorkspace ws(shared_);
        const WindowId win = ws.windowId();
        const auto enabled = [&] {
            const Command* cmd = ws.manager().commands().find(u"terminal.restartEnded"_s);
            return cmd && (!cmd->enabled || cmd->enabled(ws.manager().context(win)));
        };
        QVERIFY(!enabled());

        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId tab = ws.manager().context().tab;
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        QVERIFY(!enabled());

        QVERIFY(ws.manager().execute(u"terminal.disconnect"_s));
        QTRY_VERIFY(!ws.terminal(tab)->session().running());
        QVERIFY(enabled());

        QVERIFY(ws.manager().execute(u"terminal.restartEnded"_s));
        QTRY_VERIFY(ws.terminal(tab)->session().running());
        QVERIFY(!enabled());
    }

    // Prevents --directory from being ignored on SSH or failing silently when a server cannot run startup commands.
    void commandLineDirectoryAppliesToSshAndExplainsFallback()
    {
        SshTestServer plainServer(shared_.hostKeyFile(),
                                  SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Refuse});
        SshWorkspace ws(shared_);
        ws.configure("StrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(ws.server().port()) + "\nHost plain\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(plainServer.port()) + "\n");
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"plain"_s));

        StartupRequests requests(ws.manager(), ws.terminals(), ws.ssh(), ws.sessions());
        using Kind = StartupOptions::Request::Kind;
        StartupOptions runOpts;
        runOpts.requests = {{Kind::Server, u"box"_s}};
        runOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(runOpts);
        ws.answer(u"secret"_s);
        const TabId boxTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(boxTab).contains(u"/srv/www"_s));

        StartupOptions plainOpts;
        plainOpts.requests = {{Kind::Server, u"plain"_s}};
        plainOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(plainOpts);
        ws.answer(u"secret"_s);
        const TabId plainTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(plainTab).contains(u"welcome"_s));
        QVERIFY(ws.text(plainTab).contains(u"/srv/www"_s));

        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        StartupOptions telnetOpts;
        telnetOpts.requests = {{Kind::Server, u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())}};
        telnetOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(telnetOpts);
        const auto* msg = itemNamed(ws.view()->contentItem(), u"StatusPart/message"_s);
        QTRY_VERIFY(msg && !msg->property("text").toString().isEmpty());
    }

    // Prevents "Skip all" from prompting again for remaining pending logins or disturbing non-interactive sessions.
    void skipAllStopsPendingLoginsAndLeavesOtherSessionsAlone()
    {
        const SshKey key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        SshTestServer openServer(shared_.hostKeyFile(),
                                 SshTestServer::Accepts{
                                     .publicKey = key.publicKey.text.section(u' ', 1).toLatin1(),
                                     .commands = SshTestServer::Commands::Run,
                                     .answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
                                         if (command == remoteSystemCommand())
                                             return QByteArray();
                                         return std::nullopt;
                                     },
                                 });
        SshWorkspace ws(shared_);
        ws.setHeadless();
        const QString keyFile = ws.filePath(u"id_ed25519"_s);
        QString keyError;
        QVERIFY2(key.save(keyFile, &keyError), qPrintable(keyError));
        ws.configure("StrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(ws.server().port()) + "\nHost open\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(openServer.port()) + "\n  IdentityFile \"" + keyFile.toUtf8() + "\"\n");
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"open"_s));

        // Restore four tabs: a key-auth session queued last and three tabs needing a password.
        QVERIFY(ws.manager().settings().setValue(u"workbench.restoreSessions"_s, u"reconnect"_s));
        QVERIFY(ws.manager().settings().setValue(u"ssh.restore.maxConcurrent"_s, 2));
        WindowManager before;
        const WindowId w = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        const TabId steady = before.addTab(w, {u"open"_s, u"terminal.ssh"_s, {{u"target"_s, u"open"_s}}});
        const TabId t1 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}}});
        const TabId t2 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}}});
        const TabId t3 = before.addTab(w, {u"you@box"_s, u"terminal.ssh"_s, {{u"target"_s, u"you@box"_s}}});
        connect(&ws.ssh(), &SshSetup::loginWaits, &ws.sessions(), &SessionRestore::loginWaits);
        ws.sessions().during([&] { QVERIFY(ws.manager().restoreLayout(before.saveLayout()).ok); });

        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && prompt->activeFocusItem());
        QQuickItem* skipAllButton = itemNamed(prompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));

        for (const TabId tab : {t1, t2, t3}) {
            QTRY_VERIFY(ws.terminal(tab) && !ws.terminal(tab)->session().running() && !ws.terminal(tab)->session().waiting());
            QTRY_VERIFY(ws.text(tab).contains(u"Enter"_s));
        }
        QTRY_VERIFY(ws.text(steady).contains(u"size "_s));
        QVERIFY(ws.terminal(steady)->session().running());
        QVERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));

        // Pressing Enter on a skipped terminal prompts again normally.
        QVERIFY(ws.manager().activateTab(t1));
        QTRY_VERIFY(ws.workspace().window(w) && ws.content(t1)->hasActiveFocus());
        QTest::keyClick(ws.workspace().window(w), Qt::Key_Return);
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(t1).contains(u"size "_s));
    }

    // Covers review #8: "Skip all" ignores file browser and tunnel login questions and keeps their order.
    void skipAllKeepsFilesAndTunnelLoginsInOrder()
    {
        QTemporaryDir filesRoot;
        QVERIFY(filesRoot.isValid());
        SshTestServer filesServer(shared_.hostKeyFile(),
                                  SshTestServer::Accepts{.password = "file-pw", .files = filesRoot.path()});
        SshTestServer tunnelServer(shared_.hostKeyFile(),
                                   SshTestServer::Accepts{.password = "tunnel-pw"});
        SshWorkspace ws(shared_);
        ws.setHeadless();
        ws.configure("StrictHostKeyChecking no\n"
                     "Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(ws.server().port()) + "\n"
                     "Host filesbox\n  HostName 127.0.0.1\n  User filesuser\n  Port " + QByteArray::number(filesServer.port()) + "\n"
                     "Host tunbox\n  HostName 127.0.0.1\n  User tunuser\n  Port " + QByteArray::number(tunnelServer.port()) + "\n");
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"tunbox"_s));

        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 freePort = free.serverPort();
        free.close();
        Tunnel tunnel{.name = u"Web"_s, .server = SessionCatalog::hostReference(u"tunbox"_s),
                      .forward = {.port = freePort, .route = {u"127.0.0.1"_s, 9}}};
        QString error;
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));
        const auto stopTunnel = qScopeGuard([&] { ws.ssh().tunnels().stop(tunnel.id); });

        // Restore two SSH terminal logins concurrently so "Skip all" is offered on the first terminal prompt.
        QVERIFY(ws.manager().settings().setValue(u"workbench.restoreSessions"_s, u"reconnect"_s));
        WindowManager before;
        const WindowId w = before.createWindow(WindowKind::Workbench, {u"Order"_s, QSize(900, 600)});
        const TabId t1 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, SessionCatalog::hostReference(u"box"_s)}}});
        const TabId t2 = before.addTab(w, {u"you@box"_s, u"terminal.ssh"_s, {{u"target"_s, SessionCatalog::hostReference(u"you@box"_s)}}});
        connect(&ws.ssh(), &SshSetup::loginWaits, &ws.sessions(), &SessionRestore::loginWaits);
        ws.sessions().during([&] { QVERIFY(ws.manager().restoreLayout(before.saveLayout()).ok); });

        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && prompt->activeFocusItem());

        // While the terminal dialog is open, queue a file browser login and then a tunnel login.
        const auto place = ws.ssh().files(SessionCatalog::hostReference(u"filesbox"_s));
        QVERIFY(place);
        std::atomic<bool> filesOpened = false;
        std::jthread filesThread([place, &filesOpened](std::stop_token stop) {
            FileError fileError;
            filesOpened = place->open(stop, &fileError) != nullptr;
        });
        QTRY_VERIFY(filesServer.authRequests() >= 1);
        QCoreApplication::processEvents();

        ws.ssh().tunnels().start(tunnel.id);
        QTRY_VERIFY(tunnelServer.authRequests() >= 1);
        QCoreApplication::processEvents();

        QQuickItem* skipAllButton = itemNamed(prompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s) != prompt);

        // Both SSH terminals are skipped/ended.
        for (const TabId tab : {t1, t2}) {
            QTRY_VERIFY(ws.terminal(tab) && !ws.terminal(tab)->session().running() && !ws.terminal(tab)->session().waiting());
            QTRY_VERIFY(ws.text(tab).contains(u"Enter"_s));
        }

        // File browser question appears next (order preserved) without a "Skip all" button.
        QQuickWindow* filesDialog = nullptr;
        QTRY_VERIFY((filesDialog = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && filesDialog->activeFocusItem());
        QVERIFY2(filesDialog->title().contains(u"filesuser"_s), qPrintable(filesDialog->title()));
        {
            auto* discard = itemNamed(filesDialog->contentItem(), u"DialogDiscard"_s);
            QVERIFY(!discard || !discard->isVisible());
        }
        ws.answer(u"file-pw"_s);
        QTRY_VERIFY(filesOpened.load());

        // Tunnel question follows (not cancelled, order preserved), also without "Skip all".
        QQuickWindow* tunnelDialog = nullptr;
        QTRY_VERIFY((tunnelDialog = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && tunnelDialog->activeFocusItem());
        QVERIFY2(tunnelDialog->title().contains(u"tunuser"_s), qPrintable(tunnelDialog->title()));
        {
            auto* discard = itemNamed(tunnelDialog->contentItem(), u"DialogDiscard"_s);
            QVERIFY(!discard || !discard->isVisible());
        }
        ws.answer(u"tunnel-pw"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);
    }

    // Covers review #9: clicking "Skip all" on a jump-host's follow-up prompt still reuses the already-entered
    // shared secret (passphrase) for both queued and late-arriving logins sharing that secret.
    void skipAllReusesSharedAnswerAcrossQueuedAndLateJumpLogins()
    {
        const SshKey sharedKey = SshKey::generate(SshKey::Algorithm::Ed25519, {}, "key-pass");
        const QByteArray pubKey = sharedKey.publicKey.text.section(u' ', 1).toLatin1();

        SshTestServer jumpServer(shared_.hostKeyFile(), SshTestServer::Accepts{.publicKey = pubKey});
        SshTestServer targetServer(shared_.hostKeyFile(), SshTestServer::Accepts{.password = "target-pw"});
        SshTestServer peerQueuedServer(shared_.hostKeyFile(), SshTestServer::Accepts{.publicKey = pubKey});
        SshTestServer peerLateServer(shared_.hostKeyFile(), SshTestServer::Accepts{.publicKey = pubKey});

        // Hold peerLate's TCP connection open until after "Skip all" so its passphrase question arrives late.
        QTcpServer gate;
        QVERIFY(gate.listen(QHostAddress::LocalHost));
        QTcpSocket* clientSide = nullptr;
        connect(&gate, &QTcpServer::newConnection, &gate, [&] {
            if (!clientSide)
                clientSide = gate.nextPendingConnection();
        });

        SshWorkspace ws(shared_);
        const QString keyFile = ws.filePath(u"id_ed25519_shared"_s);
        QString keyError;
        QVERIFY2(sharedKey.save(keyFile, &keyError), qPrintable(keyError));

        const QByteArray idLine = "  IdentityFile \"" + keyFile.toUtf8() + "\"\n  IdentitiesOnly yes\n";
        ws.configure("StrictHostKeyChecking no\n"
                     "Host jump\n  HostName 127.0.0.1\n  User jumper\n  Port " + QByteArray::number(jumpServer.port()) + "\n" + idLine
                     + "Host behind\n  HostName 127.0.0.1\n  User inner\n  Port " + QByteArray::number(targetServer.port()) + "\n  ProxyJump jump\n  IdentitiesOnly yes\n"
                     + "Host peer1\n  HostName 127.0.0.1\n  User peer\n  Port " + QByteArray::number(peerQueuedServer.port()) + "\n" + idLine
                     + "Host peer2\n  HostName 127.0.0.1\n  User peer\n  Port " + QByteArray::number(gate.serverPort()) + "\n" + idLine
                     + "Host other\n  HostName 127.0.0.1\n  User stranger\n  Port " + QByteArray::number(ws.server().port()) + "\n");
        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"other"_s));

        // Open 4 tabs:
        // - behind (active -> prompts first for keyFile's passphrase on jump, then target-pw)
        // - peer1 (connects in parallel -> its keyFile passphrase question is queued in SshSetup::questions_)
        // - other (connects in parallel -> its unknown-password question is queued in SshSetup::questions_)
        // - peer2 (connects via gate -> its loginId <= skipThrough_, but its keyFile question arrives LATE after Skip all)
        QSet<PaneId> waitingPanes;
        const auto waitConn = connect(&ws.ssh(), &SshSetup::loginWaits, this, [&](PaneId pane) { waitingPanes.insert(pane); });
        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"behind"_s)));
        const TabId behindTab = ws.manager().context().tab;
        QQuickWindow* firstPrompt = nullptr;
        QTRY_VERIFY((firstPrompt = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && firstPrompt->activeFocusItem());

        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"peer1"_s)));
        const TabId peerQueuedTab = ws.manager().context().tab;
        const PaneId peerQueuedPane = ws.manager().model().panes(peerQueuedTab).first();
        QTRY_VERIFY(waitingPanes.contains(peerQueuedPane));

        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"other"_s)));
        const TabId otherTab = ws.manager().context().tab;
        const PaneId otherPane = ws.manager().model().panes(otherTab).first();
        QTRY_VERIFY(waitingPanes.contains(otherPane));

        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"peer2"_s)));
        const TabId peerLateTab = ws.manager().context().tab;
        QTRY_VERIFY(clientSide != nullptr);
        disconnect(waitConn);

        // Answer key-pass -> behindTab logs into jump, keeps turn_, and asks for targetServer's password.
        firstPrompt->requestActivate();
        ws.answer(u"key-pass"_s);

        QQuickWindow* secondPrompt = nullptr;
        QTRY_VERIFY((secondPrompt = SshWorkspace::dialog(u"SshQuestionDialog"_s)) && secondPrompt->activeFocusItem());
        QQuickItem* skipAllButton = itemNamed(secondPrompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));

        // behindTab and otherTab are skipped; queued peer1 reuses held key-pass without prompting.
        for (const TabId skippedTab : {behindTab, otherTab}) {
            QTRY_VERIFY(ws.terminal(skippedTab) && !ws.terminal(skippedTab)->session().running() && !ws.terminal(skippedTab)->session().waiting());
            QTRY_VERIFY(ws.text(skippedTab).contains(u"Enter"_s));
        }
        QTRY_VERIFY(ws.text(peerQueuedTab).contains(u"size "_s));
        QVERIFY(ws.terminal(peerQueuedTab)->session().running());

        // Now release gate so peer2 completes handshake and sends its passphrase question LATE (isSkipped == true).
        auto* serverSide = new QTcpSocket(&gate);
        serverSide->setProxy(QNetworkProxy::NoProxy);
        connect(clientSide, &QTcpSocket::readyRead, serverSide, [clientSide, serverSide] { serverSide->write(clientSide->readAll()); });
        connect(serverSide, &QTcpSocket::readyRead, clientSide, [clientSide, serverSide] { clientSide->write(serverSide->readAll()); });
        connect(serverSide, &QTcpSocket::connected, serverSide, [clientSide, serverSide] {
            if (clientSide->bytesAvailable())
                serverSide->write(clientSide->readAll());
        });
        serverSide->connectToHost(QHostAddress::LocalHost, quint16(peerLateServer.port()));

        // Late-arriving peer2 also reuses held key-pass via handleSkipped -> answers() without prompting.
        QTRY_VERIFY(ws.text(peerLateTab).contains(u"size "_s));
        QVERIFY(ws.terminal(peerLateTab)->session().running());
        QVERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));
    }

private:
    SharedSshServer shared_;
};

QTEST_MAIN(SessionRestoreTest)
#include "session_restore_test.moc"
