// SPDX-License-Identifier: MIT
// Sessions on a test server, as the user sees them. Nothing here may copy:
// the clipboard is the user's.
#include "files_page.hpp"
#include "keys_page.hpp"
#include "page_items.hpp"
#include "session_restore.hpp"
#include "sessions_page.hpp"
#include "ssh_setup.hpp"
#include "startup_requests.hpp"
#include "tunnels_page.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"
#include "files/local_files.hpp"
#include "sessions/session_tree.hpp"
#include "ssh/remote_system.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_autocomplete.hpp"
#include "terminal_setup.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMimeData>
#include <QNetworkProxy>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;
using terminal_core::Terminal;

class SshSetupTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run});
        configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n");
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        SshSetup::declareSettings(manager_->settings());
        auto* terminals = terminals_ = new TerminalSetup(*manager_, *workspace_, {}, directory_->filePath(u"user"_s));
        SessionRestore::declareSettings(manager_->settings());
        StartupRequests::declareSettings(manager_->settings());
        sessions_ = std::make_unique<SessionRestore>(*manager_, *workspace_);
        connect(terminals, &TerminalSetup::terminalCreated, sessions_.get(), &SessionRestore::follow);
        ssh_ = new SshSetup(*manager_, *workspace_, *terminals, QuickWorkspace::engine(), directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) {
            if (QQuickItem* local = terminals_->create(tab, pane))
                return local;
            return ssh_->create(tab, pane);
        });
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        list_ = manager_->addTab(window_, {u"Sessions"_s, u"sessions"_s, {}});
        QTRY_VERIFY(content(list_));
    }
    void cleanup()
    {
        sessions_.reset();
        workspace_.reset();
        manager_.reset();
        server_.reset();
        directory_.reset();
    }

    void opensAHostFromTheList()
    {
        auto* list = content(list_)->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 2); // With their heading.
        configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\nHost other\n");
        QTRY_COMPARE(list->property("count").toInt(), 3);

        auto* view = workspace_->window(window_);
        QQuickItem* first = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 1)) && first);
        clickItem(first);
        QTest::keyClick(view, Qt::Key_Return);
        QQuickWindow* trust = nullptr;
        QTRY_VERIFY((trust = dialog(u"SshQuestionDialog"_s)));
        QCOMPARE(itemNamed(trust->contentItem(), u"DialogAccept"_s)->property("text").toString(), u"Trust and connect"_s); // What it does.
        answer({});
        answer(u"wrong"_s);
        QQuickWindow* again = nullptr;
        QTRY_VERIFY((again = dialog(u"SshQuestionDialog"_s)));
        auto* field = itemNamed(again->contentItem(), u"0"_s);
        QVERIFY(field);
        QCOMPARE(field->property("displayText").toString(), QString()); // Not what was typed before.
        auto* remember = itemNamed(again->contentItem(), u"remember"_s);
        QVERIFY(remember && !remember->property("checked").toBool()); // Only when the user wants.
        answer(u"secret"_s);
        const TabId tab = manager_->context().tab;
        QVERIFY(tab != list_);
        QCOMPARE(manager_->model().tab(tab)->title, u"box"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        for (const QChar c : u"hello\r"_s)
            QTest::keyClick(view, c.toLatin1());
        QTRY_VERIFY(text(tab).contains(u"[hello]"_s));
        QVERIFY(!text(tab).contains(u"secret"_s));
    }

    void connectsToWhatIsTyped()
    {
        QVERIFY(manager_->execute(u"ssh.connect"_s));
        QQuickWindow* connect = nullptr;
        QTRY_VERIFY((connect = picker(u"ConnectPicker"_s)));
        type(connect, u"a b"_s);
        QTest::keyClick(connect, Qt::Key_Return);
        QVERIFY(picker(u"ConnectPicker"_s)); // That is no address.
        QTest::keyClick(connect, Qt::Key_A, Qt::ControlModifier);
        type(connect, u"you@127.0.0.1:%1"_s.arg(server_->port()));
        QTest::keyClick(connect, Qt::Key_Return);
        answer({});
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QVERIFY(dialog(u"SshQuestionDialog"_s)->title().contains(u"you@127.0.0.1"_s));
        answer(u"secret"_s);
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(text(tab).contains(u"size "_s));
    }

    // In the order given, also those that are hidden behind the last one.
    void opensWhatTheCommandLineNames()
    {
        const QByteArray port = QByteArray::number(server_->port());
        configure("StrictHostKeyChecking no\nHost box other\n  HostName 127.0.0.1\n  User me\n  Port " + port + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"other"_s));
        StartupRequests requests(*manager_, *terminals_, *ssh_, *sessions_);
        using Kind = StartupOptions::Request::Kind;
        StartupOptions options;
        options.requests = {{Kind::Server, u"other"_s}, {Kind::Terminal, u"none"_s}, {Kind::Server, u"box"_s}};
        options.newWindow = true;
        requests.open(options);
        answer(u"secret"_s);
        const WindowId opened = manager_->context().window;
        QVERIFY(opened != window_);
        const auto& model = manager_->model();
        const auto tabs = model.group(model.groupForTab(manager_->context(opened).tab))->tabs;
        QCOMPARE(tabs.size(), 2);
        QCOMPARE(model.tab(tabs[0])->title, u"other"_s);
        QCOMPARE(model.tab(tabs[1])->title, u"box"_s);
        for (const TabId tab : tabs)
            QTRY_VERIFY(text(tab).contains(u"size "_s));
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
        manager_->settings().setValue(u"workbench.restoreSessions"_s, setting);
        manager_->settings().setValue(u"workbench.restoreSessionsWithRequests"_s, withRequests);
        StartupOptions options;
        options.restore = told;
        if (opens)
            options.requests = {{StartupOptions::Request::Kind::Server, u"box"_s}};
        QTEST(StartupRequests(*manager_, *terminals_, *ssh_, *sessions_).restores(options), "restores");
    }

    // Enter takes the best match, and never the start of another address.
    void findsWhatWasUsedLast()
    {
        QTcpServer silent; // Whatever the name: no login asks anything.
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        const QByteArray all = "Host *\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n";
        configure("Host box\n" + all);
        const auto connect = [&](const QString& text) {
            QVERIFY(manager_->execute(u"ssh.connect"_s));
            QTRY_VERIFY(picker(u"ConnectPicker"_s));
            type(picker(u"ConnectPicker"_s), text);
            QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Return);
            QTRY_VERIFY(!picker(u"ConnectPicker"_s));
        };
        const auto reference = [&] { return SshSetup::serverOf(manager_->paneOptions(manager_->context().pane)); };
        QVERIFY(ssh_->creationMenu().isEmpty());
        connect(u"10.0.0.15"_s);
        QCOMPARE(reference(), u"10.0.0.15"_s);
        connect(u"10.0.0.1"_s);
        QCOMPARE(reference(), u"10.0.0.1"_s);
        connect(u"0.15"_s);
        QCOMPARE(reference(), u"10.0.0.15"_s);
        connect(u"bo"_s);
        QCOMPARE(reference(), SessionCatalog::hostReference(u"box"_s));
        QCOMPARE(ssh_->creationMenu().size(), 3);
        QCOMPARE(manager_->commands().find(ssh_->creationMenu().first())->title, u"Connect to box"_s);

        configure("Host other\n" + all); // Deleted: the name could mean another server now.
        QTRY_COMPARE(ssh_->creationMenu().size(), 2);
        QVERIFY(manager_->execute(ssh_->creationMenu().at(1)));
        QCOMPARE(reference(), u"10.0.0.1"_s);
        QVERIFY(manager_->execute(u"ssh.clearRecentServers"_s));
        QVERIFY(ssh_->creationMenu().isEmpty());
    }

    // A host can be changed once the user allows it, and what is open follows.
    void renamesAHost()
    {
        click(list_, u"Session-box"_s);
        QVERIFY(!manager_->execute(u"sessions.renameHost"_s));
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        const PaneId pane = manager_->context().pane;
        QCOMPARE(SshSetup::serverOf(manager_->paneOptions(pane)), SessionCatalog::hostReference(u"box"_s));
        // It asks sooner or later, and brings its tab to the front for that.
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QTest::keyClick(dialog(u"SshQuestionDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));
        QString error;
        Tunnel tunnel{.name = u"T"_s, .server = SessionCatalog::hostReference(u"me@box"_s), .forward = {.port = 1}};
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));

        QVERIFY(manager_->settings().setValue(u"ssh.config.allowEditing"_s, true));
        QVERIFY(manager_->settings().setValue(u"ssh.config.confirmWrites"_s, false));
        manager_->activateTab(list_);
        click(list_, u"Session-box"_s);
        QVERIFY(manager_->execute(u"sessions.renameHost"_s));
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"RenameHostDialog"_s)) && question->activeFocusItem());
        type(question, u"crate"_s);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().hosts().names(), QStringList(u"crate"_s));
        QCOMPARE(SshSetup::serverOf(manager_->paneOptions(pane)), SessionCatalog::hostReference(u"crate"_s));
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].server, SessionCatalog::hostReference(u"me@crate"_s));
    }

    // Made, opened and deleted on the page.
    void aSessionOfTheUsersOwn()
    {
        click(list_, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto enter = [&](const QString& field, const QString& text) {
            auto* target = itemNamed(editor->contentItem(), field);
            auto* within = target->property("editor").value<QQuickItem*>(); // Of several lines.
            (within ? within : target)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Mine"_s);
        enter(u"host"_s, u"127.0.0.1"_s);
        enter(u"port"_s, QString::number(server_->port()));
        enter(u"options"_s, u"HostName other"_s);
        QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(dialog(u"SessionDialog"_s)); // That has a field of its own.
        QVERIFY(itemNamed(editor->contentItem(), u"DialogProblem"_s)->property("text").toString().contains(u"HostName"_s));
        QTest::keyClick(editor, Qt::Key_A, Qt::ControlModifier);
        type(editor, u"SetEnv A=1"_s);
        enter(u"user"_s, u"me"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().sessions().sessions().size(), 1);

        click(list_, u"Session-Mine"_s);
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        answer({});
        answer(u"secret"_s);
        const TabId tab = manager_->context().tab;
        QCOMPARE(manager_->model().tab(tab)->title, u"Mine"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));

        manager_->activateTab(list_);
        click(list_, u"Session-Mine"_s);
        QVERIFY(manager_->execute(u"sessions.delete"_s));
        QVERIFY(ssh_->catalog().sessions().sessions().isEmpty());
        QCOMPARE(manager_->model().tab(tab)->title, u"Mine"_s); // What is open stays.
        QVERIFY(terminal(tab)->session().running());
    }

    void sessionDialogTogglesX11Forwarding()
    {
        click(list_, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"GuiBox"_s);
        enter(u"host"_s, u"127.0.0.1"_s);
        QQuickItem* x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->isVisible() && !x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().sessions().sessions().size(), 1);
        QCOMPARE(ssh_->catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"yes"_s});

        // Reopen: checkbox reflects ForwardX11 yes without duplicating it in the free-form options box.
        click(list_, u"Session-GuiBox"_s);
        QVERIFY(manager_->execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        auto* optionsEditor = field(u"options"_s)->property("editor").value<QQuickItem*>();
        QVERIFY(optionsEditor && !optionsEditor->property("text").toString().contains(u"ForwardX11"_s));

        // Unchecking removes ForwardX11.
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(!ssh_->catalog().sessions().sessions().first().options.contains(u"ForwardX11"_s));

        // Inherited Host * ForwardX11 yes: checkbox starts checked; unchecking writes ForwardX11 no and hides it from options.
        configure("Host *\n  ForwardX11 yes\n");
        click(list_, u"Session-GuiBox"_s);
        QVERIFY(manager_->execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"no"_s});

        // Reopen with explicit ForwardX11 no: stays hidden from options box and preserved when untouched.
        click(list_, u"Session-GuiBox"_s);
        QVERIFY(manager_->execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && !x11->property("checked").toBool());
        optionsEditor = field(u"options"_s)->property("editor").value<QQuickItem*>();
        QVERIFY(optionsEditor && !optionsEditor->property("text").toString().contains(u"ForwardX11"_s));
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"SessionDialog"_s));
        QCOMPARE(ssh_->catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"no"_s});
    }

    // From the dialog to what the other side gets of it.
    void aTelnetSessionOfTheUsersOwn()
    {
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        click(list_, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Switch"_s);
        field(u"kind"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_T);
        QTRY_VERIFY(!field(u"user"_s)->isVisible());
        enter(u"host"_s, u"127.0.0.1"_s);
        enter(u"port"_s, QString::number(device.serverPort()));
        field(u"encoding"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_G);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().sessions().sessions().size(), 1);

        click(list_, u"Session-Switch"_s);
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        line->write("\xc4\xe3\xba\xc3>"); // GB18030.
        QTRY_VERIFY(text(tab).contains(u"你好>"_s));
        QVERIFY(manager_->execute(u"terminal.sendBreak"_s));
        QTRY_COMPARE(line->peek(100), "\xff\xf3"_ba);
        QVERIFY(!manager_->execute(u"terminal.files"_s)); // Only SSH has some.
    }

    void aRawSessionOfTheUsersOwn()
    {
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        click(list_, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Device"_s);
        field(u"kind"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_R);
        QTRY_VERIFY(!field(u"user"_s)->isVisible());
        enter(u"host"_s, u"127.0.0.1"_s);
        QVERIFY(!field(u"DialogAccept"_s)->isEnabled());
        enter(u"port"_s, QString::number(device.serverPort()));
        QTRY_VERIFY(field(u"DialogAccept"_s)->isEnabled());
        field(u"localEcho"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().sessions().sessions().size(), 1);

        click(list_, u"Session-Device"_s);
        auto* view = workspace_->window(window_);
        QTest::keyClick(view, Qt::Key_Return);
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        QVERIFY(!manager_->execute(u"terminal.sendBreak"_s));
        QVERIFY(!manager_->execute(u"terminal.files"_s));
        line->write("\xff\xfb\x01ready>");
        QTRY_VERIFY(text(tab).contains(u"ready>"_s));
        for (const QChar c : u"hi\r"_s)
            QTest::keyClick(view, c.toLatin1());
        QTRY_VERIFY(text(tab).contains(u"ready>hi"_s));
        QTRY_COMPARE(line->peek(100), "hi\r"_ba);
    }

    // Without changing it for all others.
    void changesTheEncodingOfOneTerminal()
    {
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ssh_->open(u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())));
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        QVERIFY(manager_->execute(u"terminal.chooseEncoding"_s));
        QTRY_VERIFY(picker(u"EncodingPicker"_s));
        type(picker(u"EncodingPicker"_s), u"GB18030"_s);
        QTest::keyClick(picker(u"EncodingPicker"_s), Qt::Key_Return);
        QTRY_VERIFY(!picker(u"EncodingPicker"_s));
        line->write("\xc4\xe3\xba\xc3>");
        QTRY_VERIFY(text(tab).contains(u"你好>"_s));
        QVERIFY(manager_->execute(u"terminal.toggleBytes"_s));
        line->write("\x1b[31mA");
        QTRY_VERIFY(text(tab).contains(u"1b"_s, Qt::CaseInsensitive));
    }

    // Without a question, as there is a folder for them.
    void receivesFilesWithYmodem()
    {
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ssh_->open(u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())));
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        line->write("ready>");
        QTRY_VERIFY(text(tab).contains(u"ready>"_s));
        // Not part of the line that the user writes here.
        line->write("\x1b[6n");
        QTRY_COMPARE(line->peek(100), "\x1b[1;7R"_ba);
        line->readAll();
        QVERIFY(manager_->settings().setValue(u"terminal.receiveFolder"_s, directory_->path()));
        QVERIFY(manager_->execute(u"terminal.ymodem.receive"_s));
        QTRY_COMPARE(line->peek(100), "C"_ba); // It asks for the first block.
        QTRY_VERIFY(text(tab).contains(u"YMODEM"_s));
        terminal(tab)->session().terminal()->access([](auto& keys) { keys.sendText(u"\x03"_s); });
        QTRY_VERIFY(line->peek(100).contains("\x18\x18"));
        line->write("switch>");
        QTRY_VERIFY(text(tab).contains(u"switch>"_s));
    }

    // The next time the port has it from the start.
    void changesTheSpeedOfASerialPort()
    {
        QVERIFY(ssh_->open(u"serial://NOPORT:9600"_s));
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(text(tab).contains(u"NOPORT"_s)); // Why it does not work.
        QVERIFY(manager_->execute(u"terminal.changeBaudRate"_s));
        QTRY_VERIFY(picker(u"BaudRatePicker"_s));
        type(picker(u"BaudRatePicker"_s), u"74880"_s);
        QTest::keyClick(picker(u"BaudRatePicker"_s), Qt::Key_Return);
        QTRY_COMPARE(SshSetup::serverOf(manager_->paneOptions(manager_->model().panes(tab).first())), u"serial://NOPORT:74880"_s);
        QFile state(directory_->filePath(u"state/runtime.json"_s));
        QVERIFY(state.open(QIODevice::ReadOnly) && state.readAll().contains("NOPORT:74880")); // To offer it first.
    }

    // Made on the page; it moves along with the place for new ones.
    void aKeyOfTheUsersOwn()
    {
        QVERIFY(manager_->execute(u"ssh.keys"_s));
        const TabId page = manager_->context().tab;
        QTRY_VERIFY(content(page));
        click(page, u"KeyNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"NewKeyDialog"_s)) && editor->activeFocusItem());
        type(editor, u"work"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(itemNamed(content(page), u"TableRow/work"_s));
        const QString file = directory_->filePath(u"work"_s);
        QVERIFY(QFile::exists(file));

        AppSessionStore& store = ssh_->catalog().sessions();
        QString error;
        const QString id = store.add(u"Mine"_s, SshTarget{.host = u"box"_s}, &error);
        const auto before = store.sessions().value(id);
        auto after = before;
        after.options = {{u"IdentityFile"_s, QJsonArray{u'"' + file + u'"'}}};
        QVERIFY2(store.update(before, after, &error), qPrintable(error));

        QVERIFY(manager_->settings().setValue(KeysPage::storage, u"vault"_s));
        QQuickWindow* offer = nullptr;
        QTRY_VERIFY((offer = dialog(u"MoveKeysDialog"_s)) && offer->activeFocusItem());
        QTest::keyClick(offer, Qt::Key_Return);
        const auto keys = ssh_->catalog().keys().list().keys;
        const auto moved = std::ranges::find(keys, SessionKeys::Place::Vault, &SessionKeys::Key::place);
        QVERIFY(moved != keys.end());
        QCOMPARE(moved->sessions, QStringList(id));
        QVERIFY(QFile::exists(file)); // As the dialog proposes.
    }

    void takesSessionsFromOtherPrograms()
    {
        QFile file(directory_->filePath(u"exported.mxtsessions"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Bookmarks]\nSubRep=\nImgNum=42\nfiles=#140#7%host\n[Bookmarks_1]\nSubRep=Work\nImgNum=41\n"
                   "db=#109#0%db.example%22%me%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10\n");
        file.close();
        manager_->activateTab(list_);
        QVERIFY(manager_->execute(u"sessions.import"_s));
        QTRY_VERIFY(picker(u"ImportPicker"_s));
        type(picker(u"ImportPicker"_s), u"moba"_s);
        QTest::keyClick(picker(u"ImportPicker"_s), Qt::Key_Return);
        QTRY_VERIFY(dialog(u"ImportDialog"_s) && dialog(u"ImportDialog"_s)->activeFocusItem());
        QTest::keyClick(dialog(u"ImportDialog"_s), Qt::Key_A, Qt::ControlModifier);
        type(dialog(u"ImportDialog"_s), file.fileName());
        QTest::keyClick(dialog(u"ImportDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(dialog(u"ImportedDialog"_s));
        QTest::keyClick(dialog(u"ImportedDialog"_s), Qt::Key_Return);
        const auto& store = ssh_->catalog().sessions();
        QCOMPARE(store.sessions().size(), 1);
        QCOMPARE(session_target::text(store.sessions().first().target), u"me@db.example:22"_s);
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), store.sessions().firstKey()).first(2)),
                 QStringList({u"MobaXterm"_s, u"Work"_s}));
    }

    void staysAfterACancelledLogin()
    {
        QVERIFY(ssh_->open(u"box"_s));
        const TabId tab = manager_->context().tab;
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QTest::keyClick(dialog(u"SshQuestionDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!terminal(tab)->session().running());
        QTRY_VERIFY(text(tab).contains(u"Enter"_s));
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        answer({});
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
    }

    void trustsNewServersWithoutAskingWhenTold()
    {
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ssh_->open(u"box"_s));
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QVERIFY(itemNamed(dialog(u"SshQuestionDialog"_s)->contentItem(), u"0"_s)); // For the password.
        QVERIFY(QFile::exists(directory_->filePath(u"known_hosts"_s)));
        answer(u"secret"_s);
        QTRY_VERIFY(text(manager_->context().tab).contains(u"size "_s));
    }

    // While it is open, too.
    void aHostHasSettingsOfItsOwn()
    {
        configure("Host box other\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n");
        QTRY_COMPARE(ssh_->catalog().hosts().names().size(), 2);
        QVERIFY(ssh_->open(u"box"_s));
        const TabId box = manager_->context().tab;
        QVERIFY(ssh_->open(u"other"_s));
        const TabId other = manager_->context().tab;
        QTRY_VERIFY(terminal(box) && terminal(other));
        QVERIFY(QDir().mkpath(directory_->filePath(u"user"_s)));
        QFile file(directory_->filePath(u"user/ssh-alias-overrides.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray("{'box': {'settings': {'terminal.tabTitle': 'My ${host}'}}}").replace('\'', '"'));
        file.close();
        QTRY_COMPARE(manager_->model().tab(box)->title, u"My box"_s);
        QCOMPARE(manager_->model().tab(other)->title, u"other"_s);
    }

    void startsAgainInTheSameDirectory()
    {
        QVERIFY(ssh_->open(u"box"_s));
        const TabId tab = manager_->context().tab;
        answer({});
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        QVERIFY(!text(tab).contains(u"/srv/www"_s));
        for (const char c : QByteArrayView("report /srv/www\rexit 3\r"))
            QTest::keyClick(workspace_->window(window_), c);
        QTRY_VERIFY(!terminal(tab)->session().running());
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        QTRY_VERIFY(text(tab).contains(u"/srv/www"_s)); // In the command, which the server shows.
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
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(manager_->settings().setValue(u"workbench.restoreSessions"_s, byItself ? u"reconnect"_s : u"layout"_s));
        QVERIFY(manager_->settings().setValue(u"ssh.restore.maxConcurrent"_s, 1)); // So what is shown asks.
        const QVariantMap box{{u"target"_s, u"box"_s}};
        WindowManager before;
        const WindowId window = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        QVariantMap inside = box;
        inside.insert(TerminalSetup::directoryKey, u"/srv/www"_s);
        const TabId hidden = before.addTab(window, {u"box"_s, u"terminal.ssh"_s, inside});
        const TabId shown = before.addTab(window, {u"box"_s, u"terminal.ssh"_s, box});
        connect(ssh_, &SshSetup::loginWaits, sessions_.get(), &SessionRestore::loginWaits);
        sessions_->during([&] { QVERIFY(manager_->restoreLayout(before.saveLayout()).ok); });
        if (!byItself) {
            QTRY_VERIFY(text(shown).contains(u"Enter"_s));
            QVERIFY(text(hidden).contains(u"Enter"_s));
            QVERIFY(manager_->execute(u"terminal.restartEnded"_s));
        }
        answer(u"secret"_s);
        QTRY_VERIFY(text(shown).contains(u"size "_s));
        QTRY_VERIFY(text(hidden).contains(u"size "_s));
        QVERIFY(text(hidden).contains(u"/srv/www"_s)); // In the command, which the server shows.
        QVERIFY(!text(shown).contains(u"/srv/www"_s));
        QCOMPARE(manager_->context().tab, shown);
        QCOMPARE(server_->logins(), 1);
        QVERIFY(manager_->execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(server_->connections(), 0);
        QVERIFY(text(hidden).contains(u"Disconnected"_s));
    }

    // Terminals for which others log in, or for which the user has to, do not
    // keep the rest from connecting. What the user ends does not start later.
    void connectsSomeAtATime()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        configure("Host box\n  Port " + QByteArray::number(server_->port()) + "\nHost silent*\n  Port " + QByteArray::number(silent.serverPort())
                  + "\nHost *\n  HostName 127.0.0.1\n  User me\n");
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(manager_->settings().setValue(u"ssh.restore.maxConcurrent"_s, 1));
        WindowManager before;
        const WindowId window = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        const auto add = [&](const QString& target) { return before.addTab(window, {target, u"terminal.ssh"_s, {{u"target"_s, target}}}); };
        const TabId last = add(u"silent2"_s);
        const TabId third = add(u"silent"_s);
        const TabId second = add(u"box"_s);
        const TabId shown = add(u"box"_s);
        connect(ssh_, &SshSetup::loginWaits, sessions_.get(), &SessionRestore::loginWaits);
        sessions_->during([&] { QVERIFY(manager_->restoreLayout(before.saveLayout()).ok); });
        QTRY_VERIFY(terminal(third) && terminal(third)->session().running());
        QVERIFY(terminal(shown)->session().running() && terminal(second)->session().running());
        QVERIFY(terminal(last)->session().waiting());
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));

        QVERIFY(manager_->execute(u"terminal.disconnectAll"_s));
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));
        QVERIFY(manager_->activateTab(last));
        QTRY_VERIFY(!content(last)->size().isEmpty());
        for (const TabId tab : {shown, second, third, last}) {
            QVERIFY(!terminal(tab)->session().running());
            QVERIFY(text(tab).contains(u"Disconnected"_s));
        }
    }

    void connectsAgainAfterTheConnectionIsLost()
    {
        QVERIFY(ssh_->open(u"box"_s));
        const TabId tab = manager_->context().tab;
        answer({});
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        for (const char c : QByteArrayView("drop\r"))
            QTest::keyClick(workspace_->window(window_), c);
        QTRY_VERIFY(text(tab).count(u"size "_s) == 2); // Without asking for the password again.
        QCOMPARE(server_->logins(), 2);
        QVERIFY(manager_->settings().setValue(u"ssh.reconnect.enabled"_s, false));
        for (const char c : QByteArrayView("drop\r"))
            QTest::keyClick(workspace_->window(window_), c);
        QTRY_VERIFY(!terminal(tab)->session().running());
        QVERIFY(!terminal(tab)->session().retrying());
    }

    // One that goes with the terminals of its server, and tells them of it.
    void lendsTheNetworkToATerminal()
    {
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 port = free.serverPort();
        free.close();
        Tunnel tunnel{.name = u"Lent"_s, .server = u"box"_s, .atServer = true, .start = Tunnel::Start::WithTerminal, .environment = true};
        tunnel.forward.port = port;
        QString error;
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));
        const auto listens = [&] {
            QTcpSocket socket;
            socket.setProxy(QNetworkProxy::NoProxy);
            socket.connectToHost(u"127.0.0.1"_s, port);
            return socket.waitForConnected(100);
        };
        QVERIFY(ssh_->open(u"box"_s));
        const TabId tab = manager_->context().tab;
        answer({});
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"http_proxy=http://127.0.0.1:"_s + QString::number(port)));
        QTRY_VERIFY(listens());
        QCOMPARE(server_->logins(), 1);
        QVERIFY(manager_->closeTab(tab));
        QTRY_VERIFY(!listens());
    }

    void makesATunnelOnThePage()
    {
        QTcpServer web; // What only the server is meant to reach.
        QVERIFY(web.listen(QHostAddress::LocalHost));
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 port = free.serverPort();
        free.close();

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TunnelNew"_s);
        fill(tab, u"TunnelName"_s, u"Panel"_s);
        fill(tab, u"TunnelServer"_s, u"box"_s);
        fill(tab, u"TunnelPort"_s, QString::number(port));
        click(tab, u"TunnelApply"_s); // Without where it leads.
        auto* pageModel = content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(pageModel);
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"hostPort"_s);
        QVERIFY(!pageModel->property("problem").toString().isEmpty());
        QTRY_VERIFY(itemNamed(content(tab), u"TunnelHostPort"_s)->hasActiveFocus());
        QVERIFY(ssh_->tunnels().store().tunnels().isEmpty());
        fill(tab, u"TunnelHostPort"_s, QString::number(web.serverPort()));
        click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(content(tab), u"TableRow/Panel"_s));

        // The actions column lies beyond the narrowed table when the inspector is open; scroll it into view.
        auto* list = itemNamed(content(tab), u"TunnelsList"_s);
        QVERIFY(list);
        QMetaObject::invokeMethod(list, "showColumn", Q_ARG(int, 7));
        click(tab, u"TunnelToggle"_s);
        answer({});
        answer(u"secret"_s);
        const QString id = ssh_->tunnels().store().tunnels().firstKey();
        QTRY_COMPARE(ssh_->tunnels().state(id).step, Tunnels::State::Step::Open);
        QTcpSocket browser;
        browser.setProxy(QNetworkProxy::NoProxy);
        browser.connectToHost(u"127.0.0.1"_s, port);
        QTRY_VERIFY(web.hasPendingConnections());

        // Edits stay in a draft until Apply, and renaming does not stop it.
        fill(tab, u"TunnelName"_s, u"Metrics"_s);
        QVERIFY(itemNamed(content(tab), u"TableRow/Panel"_s));
        QCOMPARE(ssh_->tunnels().store().tunnels()[id].name, u"Panel"_s);
        click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(content(tab), u"TableRow/Metrics"_s));
        QCOMPARE(ssh_->tunnels().state(id).step, Tunnels::State::Step::Open);
        click(tab, u"TunnelToggle"_s);
        QTRY_COMPARE(browser.state(), QAbstractSocket::UnconnectedState);

        click(tab, u"TunnelDelete"_s);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"RemoveTunnelDialog"_s)));
        QTRY_VERIFY(question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(ssh_->tunnels().store().tunnels().isEmpty());
        QTRY_COMPARE(itemNamed(content(tab), u"TunnelsList"_s)->property("count").toInt(), 0);
        QVERIFY(!itemNamed(content(tab), u"TunnelSettings"_s)->isVisible()); // A change there would bring it back.
    }

    // Editing a tunnel modifies only a draft; Apply/Revert stay disabled until
    // edited, invalid Apply points out the offending field without touching the
    // running tunnel, and valid Apply updates the running tunnel.
    void tunnelEditsStayInDraftUntilApplied()
    {
        QTcpServer web;
        QVERIFY(web.listen(QHostAddress::LocalHost));
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 firstPort = hold1.serverPort();
        const quint16 secondPort = hold2.serverPort();
        QVERIFY(firstPort != secondPort);
        hold1.close();

        QString error;
        Tunnel tunnel{.name = u"Web"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = firstPort, .route = {.host = u"127.0.0.1"_s, .port = web.serverPort()}}};
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Web"_s);
        auto* apply = itemNamed(content(tab), u"TunnelApply"_s);
        auto* revert = itemNamed(content(tab), u"TunnelRevert"_s);
        auto* pageModel = content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(apply && revert && pageModel);
        QVERIFY(!apply->isEnabled() && !revert->isEnabled());

        // Start tunnel on firstPort.
        click(tab, u"TunnelPanelToggle"_s);
        answer({});
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Editing port enables Apply/Revert but does not save or interrupt the running tunnel.
        fill(tab, u"TunnelPort"_s, u"99999"_s);
        QTRY_VERIFY(apply->isEnabled() && revert->isEnabled());
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].forward.port, int(firstPort));
        QCOMPARE(ssh_->tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Applying an invalid port points out the port field and does not save.
        click(tab, u"TunnelApply"_s);
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"port"_s);
        QTRY_VERIFY(itemNamed(content(tab), u"TunnelPort"_s)->hasActiveFocus());
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].forward.port, int(firstPort));
        QCOMPARE(ssh_->tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Reverting restores the saved port and disables both buttons.
        click(tab, u"TunnelRevert"_s);
        QTRY_VERIFY(!apply->isEnabled() && !revert->isEnabled());
        QCOMPARE(itemNamed(content(tab), u"TunnelPort"_s)->property("text").toString(), QString::number(firstPort));

        // Applying a valid new port saves and moves the running tunnel onto secondPort, releasing firstPort.
        hold2.close();
        fill(tab, u"TunnelPort"_s, QString::number(secondPort));
        QTRY_VERIFY(apply->isEnabled());
        click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(!apply->isEnabled() && !revert->isEnabled());
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].forward.port, int(secondPort));
        QTRY_COMPARE(ssh_->tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, firstPort));
        QTcpSocket probe;
        probe.setProxy(QNetworkProxy::NoProxy);
        probe.connectToHost(u"127.0.0.1"_s, secondPort);
        QTRY_VERIFY(web.hasPendingConnections());
        ssh_->tunnels().stop(tunnel.id);
    }

    // A newly created tunnel stays a draft until applied, and Cancel discards it.
    void newTunnelDraftCancelsWithoutSaving()
    {
        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TunnelNew"_s);
        auto* apply = itemNamed(content(tab), u"TunnelApply"_s);
        QVERIFY(apply && !apply->isEnabled());
        fill(tab, u"TunnelName"_s, u"Temporary"_s);
        QTRY_VERIFY(apply->isEnabled());
        QVERIFY(ssh_->tunnels().store().tunnels().isEmpty());
        click(tab, u"TunnelCancel"_s);
        QTRY_VERIFY(!itemNamed(content(tab), u"TunnelSettings"_s)->isVisible());
        QVERIFY(ssh_->tunnels().store().tunnels().isEmpty());
    }

    // Switching tunnels or closing the tunnels page/window with unapplied edits
    // prompts Apply / Don't save / Cancel.
    void unsavedTunnelDraftPromptsOnSwitchAndClose()
    {
        QString error;
        Tunnel first{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s),
                     .forward = {.port = 18081, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        Tunnel second{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = 18082, .route = {.host = u"127.0.0.1"_s, .port = 81}}};
        QVERIFY2(ssh_->tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(second, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Alpha"_s);
        fill(tab, u"TunnelName"_s, u"AlphaEdited"_s);

        // Switching to Beta: Cancel stays on Alpha with the draft intact.
        click(tab, u"TableRow/Beta"_s);
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        QCOMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"AlphaEdited"_s);
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        // Switching to Beta: Don't save discards the draft and switches to Beta.
        click(tab, u"TableRow/Beta"_s);
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogDiscard"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        QTRY_COMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"Beta"_s);
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        // Switching to Alpha with an invalid draft: Apply keeps Beta open and points out the field.
        fill(tab, u"TunnelPort"_s, u"0"_s);
        click(tab, u"TableRow/Alpha"_s);
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        auto* pageModel = content(tab)->property("tunnels").value<QObject*>();
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"port"_s);
        QCOMPARE(pageModel->property("selected").toString(), second.id);

        // Switching to Alpha with a valid draft: Apply saves Beta and switches to Alpha.
        fill(tab, u"TunnelPort"_s, u"18092"_s);
        click(tab, u"TableRow/Alpha"_s);
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        QTRY_COMPARE(pageModel->property("selected").toString(), first.id);
        QCOMPARE(ssh_->tunnels().store().tunnels()[second.id].forward.port, 18092);

        // Closing the tab with a draft: Cancel keeps it open, Apply saves and closes it.
        fill(tab, u"TunnelName"_s, u"AlphaSaved"_s);
        QVERIFY(!manager_->closeTab(tab));
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        QVERIFY(manager_->model().tab(tab));
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        QVERIFY(!manager_->closeTab(tab));
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!manager_->model().tab(tab));
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].name, u"AlphaSaved"_s);

        // Closing the window with a draft: Don't save discards and closes the window.
        const TabId tab2 = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab2));
        click(tab2, u"TableRow/AlphaSaved"_s);
        fill(tab2, u"TunnelName"_s, u"Dropped"_s);
        QVERIFY(!manager_->requestCloseWindow(window_));
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogDiscard"_s));
        QTRY_VERIFY(!manager_->model().window(window_));
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].name, u"AlphaSaved"_s);
    }

    // External tunnel file changes update an unmodified selection immediately,
    // while keeping an active draft untouched until reverted.
    void externalTunnelFileChangeRespectsDraft()
    {
        QString error;
        Tunnel tunnel{.name = u"Initial"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = 18083, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Initial"_s);
        const auto writeFile = [&](const QByteArray& name, int port) {
            QFile file(directory_->filePath(u"user/tunnels/%1.json"_s.arg(tunnel.id)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("{\"name\": \"" + name + "\", \"server\": \"box\", \"type\": \"local\", \"listen\": \""
                       + QByteArray::number(port) + "\", \"to\": \"127.0.0.1:80\"}");
        };

        // Without a draft, external changes flow straight into the inspector.
        writeFile("FromDisk", 18084);
        QTRY_COMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"FromDisk"_s);
        QCOMPARE(itemNamed(content(tab), u"TunnelPort"_s)->property("text").toString(), u"18084"_s);

        // With a draft, external changes do not overwrite the draft; Revert loads them.
        fill(tab, u"TunnelName"_s, u"MyDraft"_s);
        writeFile("ExternalAgain", 18085);
        QTRY_VERIFY(itemNamed(content(tab), u"TableRow/ExternalAgain"_s));
        QCOMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"MyDraft"_s);
        QCOMPARE(itemNamed(content(tab), u"TunnelPort"_s)->property("text").toString(), u"18084"_s);

        click(tab, u"TunnelRevert"_s);
        QTRY_COMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"ExternalAgain"_s);
        QCOMPARE(itemNamed(content(tab), u"TunnelPort"_s)->property("text").toString(), u"18085"_s);
    }

    // Starting a tunnel with unapplied edits asks to apply first, while stopping
    // a running tunnel or starting another undrafted tunnel runs directly.
    void startingDraftedTunnelAsksToApplyFirst()
    {
        QTcpServer holdOld, holdNew, holdOther;
        QVERIFY(holdOld.listen(QHostAddress::LocalHost));
        QVERIFY(holdNew.listen(QHostAddress::LocalHost));
        QVERIFY(holdOther.listen(QHostAddress::LocalHost));
        const quint16 oldPort = holdOld.serverPort();
        const quint16 newPort = holdNew.serverPort();
        const quint16 otherPort = holdOther.serverPort();
        QVERIFY(oldPort != newPort && oldPort != otherPort && newPort != otherPort);
        holdOld.close();
        QString error;
        Tunnel first{.name = u"Drafted"_s, .server = SessionCatalog::hostReference(u"box"_s),
                     .forward = {.port = oldPort}};
        Tunnel second{.name = u"Clean"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = otherPort}};
        QVERIFY2(ssh_->tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(second, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Drafted"_s);

        // Start, then edit: stopping while drafted works directly without asking.
        click(tab, u"TunnelPanelToggle"_s);
        answer({});
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->tunnels().state(first.id).step, Tunnels::State::Step::Open);

        fill(tab, u"TunnelPort"_s, QString::number(newPort));
        click(tab, u"TunnelPanelToggle"_s);
        QTRY_COMPARE(ssh_->tunnels().state(first.id).step, Tunnels::State::Step::Stopped);
        QVERIFY(!dialog(u"ApplyTunnelDialog"_s));

        // Starting the drafted tunnel asks to apply first: Cancel leaves it stopped and unapplied.
        click(tab, u"TunnelPanelToggle"_s);
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = dialog(u"ApplyTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!dialog(u"ApplyTunnelDialog"_s));
        QCOMPARE(ssh_->tunnels().state(first.id).step, Tunnels::State::Step::Stopped);
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].forward.port, int(oldPort));

        // Starting another tunnel without a draft runs immediately without asking.
        holdOther.close();
        auto* pageModel = content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(QMetaObject::invokeMethod(pageModel, "toggle", Q_ARG(QString, second.id)));
        QVERIFY(!dialog(u"ApplyTunnelDialog"_s));
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->tunnels().state(second.id).step, Tunnels::State::Step::Open);
        ssh_->tunnels().stop(second.id);

        // Accepting ApplyTunnelDialog applies the draft and starts with the new port.
        holdNew.close();
        click(tab, u"TunnelPanelToggle"_s);
        QTRY_VERIFY((prompt = dialog(u"ApplyTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"ApplyTunnelDialog"_s));
        QCOMPARE(ssh_->tunnels().store().tunnels()[first.id].forward.port, int(newPort));
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->tunnels().state(first.id).step, Tunnels::State::Step::Open);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, oldPort));
        ssh_->tunnels().stop(first.id);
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
        QVERIFY(ssh_->open(u"box"_s));
        answer({});
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        const TabId first = manager_->context().tab;
        QVERIFY(ssh_->open(u"you@box"_s)); // Another login.
        const TabId second = manager_->context().tab;
        QTRY_VERIFY(text(second).contains(u"127.0.0.1"_s));
        QTest::qWait(300);
        QCOMPARE(dialogs(), 1);
        const QString title = dialog(u"SshQuestionDialog"_s)->title();
        answer(u"wrong"_s);
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QCOMPARE(dialog(u"SshQuestionDialog"_s)->title(), title);
        answered_ = dialog(u"SshQuestionDialog"_s);
        QVERIFY(closed ? manager_->closeTab(first) : manager_->execute(u"terminal.disconnect"_s));
        answer(u"secret"_s);
        QTRY_VERIFY(text(second).contains(u"size "_s));
        QCOMPARE(server_->logins(), 1);
    }

    void detectsCachesAndPrunesRemoteSystem()
    {
        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{.password = "secret", .commands = SshTestServer::Commands::Run};
        accepts.execRequests = &execCount;
        accepts.answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
            if (command == remoteSystemCommand())
                return QByteArray("=begin\nLinux\nID=ubuntu\n");
            return std::nullopt;
        };
        SshTestServer probeServer(directory_->filePath(u"probe_key"_s), accepts);

        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(manager_->settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QString error;
        const QString id = ssh_->catalog().sessions().add(
            u"UbuntuBox"_s, SshTarget{.host = u"127.0.0.1"_s, .user = u"me"_s, .port = probeServer.port()}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        const QString ref = SessionCatalog::reference(id);

        QSignalSpy systemSpy(ssh_, &SshSetup::systemChanged);
        QVERIFY(ssh_->open(ref));
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->systemOf(ref), u"ubuntu"_s);
        QCOMPARE(systemSpy.count(), 1);
        QCOMPARE(systemSpy.first().first().toString(), ref);
        QCOMPARE(manager_->tabSymbol(manager_->context().tab), u"os/ubuntu"_s);
        QCOMPARE(execCount.load(), 1);

        QFile cache(directory_->filePath(u"state/remote-systems.json"_s));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        QVERIFY(cache.readAll().contains("ubuntu"));

        // A second terminal sharing the same connection does not probe again.
        QVERIFY(ssh_->open(ref));
        const TabId second = manager_->context().tab;
        QTRY_VERIFY(text(second).contains(u"size "_s));
        for (const char c : QByteArrayView("ping\r"))
            QTest::keyClick(workspace_->window(window_), c);
        QTRY_VERIFY(text(second).contains(u"[ping]"_s));
        QCOMPARE(execCount.load(), 1);

        // Deleting the session clears its cached system.
        QVERIFY2(ssh_->catalog().sessions().remove(id, &error), qPrintable(error));
        QTRY_VERIFY(ssh_->systemOf(ref).isEmpty());
        QVERIFY(systemSpy.count() >= 2);

        QVERIFY(manager_->execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(probeServer.connections(), 0);
    }

    void respectsDetectSystemSettingPerHost()
    {
        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{.password = "secret", .commands = SshTestServer::Commands::Run};
        accepts.execRequests = &execCount;
        accepts.answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
            if (command == remoteSystemCommand())
                return QByteArray("=begin\nLinux\nID=fedora\n");
            return std::nullopt;
        };
        SshTestServer probeServer(directory_->filePath(u"probe_key2"_s), accepts);

        configure("StrictHostKeyChecking no\nHost quiet\n  HostName 127.0.0.1\n  User me\n  Port "
                  + QByteArray::number(probeServer.port()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"quiet"_s));
        QVERIFY(QDir().mkpath(directory_->filePath(u"user"_s)));
        QFile overrides(directory_->filePath(u"user/ssh-alias-overrides.json"_s));
        QVERIFY(overrides.open(QIODevice::WriteOnly));
        overrides.write(QByteArray("{'quiet': {'settings': {'ssh.detectSystem': false}}}").replace('\'', '"'));
        overrides.close();
        const QString ref = SessionCatalog::hostReference(u"quiet"_s);
        QTRY_VERIFY(ssh_->catalog().find(ref) && !ssh_->catalog().find(ref)->settings.value(u"ssh.detectSystem"_s).toBool(true));

        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(manager_->settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QVERIFY(ssh_->open(ref));
        const TabId tab = manager_->context().tab;
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        for (const char c : QByteArrayView("hi\r"))
            QTest::keyClick(workspace_->window(window_), c);
        QTRY_VERIFY(text(tab).contains(u"[hi]"_s));
        QCOMPARE(execCount.load(), 0);
        QVERIFY(ssh_->systemOf(ref).isEmpty());

        QVERIFY(manager_->execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(probeServer.connections(), 0);
    }

    // Renaming a tunnel keeps its original server reference even when a session
    // and an OpenSSH host share the same display name.
    void renamingTunnelKeepsServerReferenceWhenNamesCollide()
    {
        QString error;
        const QString sessionId = ssh_->catalog().sessions().add(
            u"box"_s, SshTarget{.host = u"other.example"_s, .port = 2222}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));

        const QString hostRef = SessionCatalog::hostReference(u"box"_s);
        Tunnel tunnel{.name = u"Portal"_s, .server = hostRef, .forward = {.port = 18080, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Portal"_s);
        fill(tab, u"TunnelName"_s, u"Renamed"_s);
        click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(content(tab), u"TableRow/Renamed"_s));
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].server, hostRef);
    }

    // Session search auto-selects the first connectable match so Enter connects
    // directly, and keeps folders open during search without altering their
    // collapsed state.
    void searchAutoSelectsFirstConnectableAndPreservesFoldState()
    {
        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString id = store.add(u"Web"_s, SshTarget{.host = u"127.0.0.1"_s, .user = u"me"_s, .port = server_->port()}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({session_tree::Node{.name = u"Work"_s, .children = {session_tree::Node{.id = id}}}}, &error), qPrintable(error));

        auto* sessionsPage = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(sessionsPage);
        const auto rowOfName = [&](const QString& target) {
            for (int i = 0; i < sessionsPage->rowCount(); ++i) {
                if (sessionsPage->data(sessionsPage->index(i), Qt::UserRole + 1).toString() == target)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOfName(u"Web"_s) >= 0);

        // Collapse Work before searching.
        click(list_, u"SessionFold-Work"_s);
        QTRY_VERIFY(rowOfName(u"Web"_s) < 0);

        // Typing a search query expands Work, auto-selects Web, and disables folding.
        QQuickWindow* view = workspace_->window(window_);
        click(list_, u"SessionsFilter"_s);
        type(view, u"Web"_s);
        QTRY_VERIFY(rowOfName(u"Web"_s) >= 0);
        QCOMPARE(sessionsPage->current(), rowOfName(u"Web"_s));
        QQuickItem* fold = itemNamed(content(list_), u"SessionFold-Work"_s);
        QVERIFY(fold && !fold->isEnabled());

        // Activating the folder row during search does not collapse it or change its saved state.
        sessionsPage->setCurrent(rowOfName(u"Work"_s));
        sessionsPage->activate();
        QVERIFY(rowOfName(u"Web"_s) >= 0);

        // Clearing search restores Work's collapsed state.
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(rowOfName(u"Web"_s) < 0);

        // Searching from no selection and pressing Enter connects directly.
        sessionsPage->setCurrent(-1);
        click(list_, u"SessionsFilter"_s);
        type(view, u"box"_s);
        QTRY_COMPARE(sessionsPage->current(), rowOfName(u"box"_s));
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_VERIFY(manager_->context().tab != list_);
        QCOMPARE(manager_->model().tab(manager_->context().tab)->title, u"box"_s);
        QVERIFY(manager_->closeTab(manager_->context().tab));
    }

    // One can go on meanwhile, only not make another.
    void newKeyIsMadeInTheBackground()
    {
        QVERIFY(manager_->execute(u"ssh.keys"_s));
        const TabId page = manager_->context().tab;
        QTRY_VERIFY(content(page));
        auto* keysPage = qobject_cast<KeysPage*>(content(page)->property("keys").value<QObject*>());
        QVERIFY(keysPage);

        click(page, u"KeyNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"NewKeyDialog"_s)) && editor->activeFocusItem());
        type(editor, u"async_key"_s);
        QKeyEvent acceptKey(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(editor, &acceptKey);

        // Before queued completion runs, generation is active and New Key is disabled.
        QVERIFY(keysPage->generating());
        QVERIFY(!itemNamed(content(page), u"KeyNew"_s)->isEnabled());
        keysPage->create();
        QVERIFY(!dialog(u"NewKeyDialog"_s));

        QTRY_VERIFY(!keysPage->generating());
        QTRY_VERIFY(itemNamed(content(page), u"TableRow/async_key"_s));
        QVERIFY(itemNamed(content(page), u"KeyNew"_s)->isEnabled());
        QVERIFY(QFile::exists(directory_->filePath(u"async_key"_s)));
        QVERIFY(manager_->closeTab(page));
    }

    // Prevents truncated session names and addresses from lacking a full-text tooltip.
    void truncatedSessionRowShowsFullToolTip()
    {
        const QString longName = u"production-eu-west-primary-bastion-gateway-host"_s;
        const QString longHost = u"bastion.internal.eu-west-1.production.example.com"_s;
        QString error;
        const QString id = ssh_->catalog().sessions().add(
            longName, SshTarget{.host = longHost, .user = u"ops"_s, .port = 22}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        auto* view = workspace_->window(window_);
        QVERIFY(view && QTest::qWaitForWindowActive(view));
        manager_->resizeWindow(window_, QSize(320, 480));
        QQuickItem* rowItem = nullptr;
        QTRY_VERIFY((rowItem = itemNamed(content(list_), u"Session-"_s + longName)) && rowItem->property("truncated").toBool());
        const QString tipText = rowItem->property("tip").toString();
        QVERIFY(tipText.contains(longName));
        QVERIFY(tipText.contains(longHost));

        QObject* tip = nullptr;
        for (auto* child : rowItem->findChildren<QObject*>(Qt::FindDirectChildrenOnly))
            if (child->inherits("QQuickToolTip")) tip = child;
        QVERIFY(tip);
        tip->setProperty("delay", 0);
        const QPoint at = rowItem->mapToScene({rowItem->width() / 3, rowItem->height() / 2}).toPoint();
        QTest::mouseMove(view, at - QPoint(4, 0));
        QTest::mouseMove(view, at);
        QTRY_VERIFY(tip->property("opened").toBool());
        QCOMPARE(tip->property("text").toString(), tipText);
    }

    // Prevents KeysPage and TunnelsPage from losing sorting or column settings when reopened,
    // or letting two open TunnelsPage tabs diverge or overwrite each other.
    void keysAndTunnelsTablesSortAndRememberColumns()
    {
        QVERIFY(manager_->execute(u"ssh.keys"_s));
        const TabId keysTab = manager_->context().tab;
        QTRY_VERIFY(content(keysTab));
        auto* keys = qobject_cast<KeysPage*>(content(keysTab)->property("keys").value<QObject*>());
        QVERIFY(keys);
        keys->sortBy(u"type"_s, true);
        keys->setColumns({
            QVariantMap{{u"role"_s, u"fingerprint"_s}, {u"shown"_s, false}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 180}},
            QVariantMap{{u"role"_s, u"type"_s}, {u"shown"_s, true}, {u"width"_s, 120}},
        });
        QVERIFY(manager_->closeTab(keysTab));

        QVERIFY(manager_->execute(u"ssh.keys"_s));
        const TabId keysAgain = manager_->context().tab;
        QTRY_VERIFY(content(keysAgain));
        auto* keysRestored = qobject_cast<KeysPage*>(content(keysAgain)->property("keys").value<QObject*>());
        QVERIFY(keysRestored);
        QCOMPARE(keysRestored->sortRole(), u"type"_s);
        QVERIFY(keysRestored->sortDescending());
        QCOMPARE(keysRestored->columns().first().toMap().value(u"role"_s).toString(), u"name"_s);
        QVERIFY(keysRestored->columns().first().toMap().value(u"shown"_s).toBool());
        QTRY_VERIFY(itemNamed(content(keysAgain), u"TableHeading/name"_s));
        QTRY_VERIFY(!itemNamed(content(keysAgain), u"TableHeading/fingerprint"_s));
        QVERIFY(manager_->closeTab(keysAgain));

        // Seed two tunnels so TunnelsList is visible and test real UI drag, resize, hide, and two-tab sync.
        QString error;
        Tunnel t1{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18201}};
        Tunnel t2{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18202}};
        QVERIFY2(ssh_->tunnels().store().save(t1, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(t2, &error), qPrintable(error));

        const TabId tunnelsTab1 = manager_->addTab(window_, {u"Tunnels 1"_s, u"tunnels"_s, {}});
        const TabId tunnelsTab2 = manager_->addTab(window_, {u"Tunnels 2"_s, u"tunnels"_s, {}});
        QVERIFY(manager_->activateTab(tunnelsTab1));
        QTRY_VERIFY(content(tunnelsTab1) && content(tunnelsTab2));
        auto* tunnels1 = qobject_cast<TunnelsPage*>(content(tunnelsTab1)->property("tunnels").value<QObject*>());
        auto* tunnels2 = qobject_cast<TunnelsPage*>(content(tunnelsTab2)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels1 && tunnels2);
        auto* view = workspace_->window(window_);
        QVERIFY(view && QTest::qWaitForWindowActive(view));

        // 1. Real header drag: drag Server before Kind in tab 1.
        QQuickItem* serverHeading = nullptr;
        QQuickItem* kindHeading = nullptr;
        QTRY_VERIFY((serverHeading = itemNamed(content(tunnelsTab1), u"TableHeading/server"_s))
                    && (kindHeading = itemNamed(content(tunnelsTab1), u"TableHeading/kind"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromServer = serverHeading->mapToScene(serverHeading->boundingRect().center()).toPoint();
        const QPoint overKind = kindHeading->mapToScene(kindHeading->boundingRect().center()).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromServer);
        QTest::mouseMove(view, (fromServer + overKind) / 2);
        QTest::mouseMove(view, overKind);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overKind);
        QTRY_VERIFY(itemNamed(content(tunnelsTab1), u"TableHeading/server"_s)->x()
                    < itemNamed(content(tunnelsTab1), u"TableHeading/kind"_s)->x());

        // 2. Real divider resize: widen Server by 40px in tab 1.
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const double serverBefore = itemNamed(content(tunnelsTab1), u"TableHeading/server"_s)->width();
        QQuickItem* divider = itemNamed(content(tunnelsTab1), u"TableLine/kind"_s);
        QVERIFY(divider);
        const QPoint divStart = divider->mapToScene(divider->boundingRect().center()).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, divStart);
        QTest::mouseMove(view, divStart + QPoint(40, 0));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, divStart + QPoint(40, 0));
        QTRY_VERIFY(itemNamed(content(tunnelsTab1), u"TableHeading/server"_s)->width() >= serverBefore + 30.0);
        const double resizedServer = itemNamed(content(tunnelsTab1), u"TableHeading/server"_s)->width();

        // 3. Real header menu hide: hide Kind in tab 1.
        QQuickItem* kindNow = itemNamed(content(tunnelsTab1), u"TableHeading/kind"_s);
        auto* headerMenu = itemNamed(content(tunnelsTab1), u"TunnelsList"_s)->findChild<QObject*>(u"TableHeaderMenu"_s);
        QVERIFY(kindNow && headerMenu && QQuickTest::qWaitForPolish(view));
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, kindNow->mapToScene(kindNow->boundingRect().center()).toPoint());
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QQuickItem* kindItem = itemNamed(menuContent, u"TableColumnItem/kind"_s);
        QTRY_VERIFY(kindItem && kindItem->window());
        QVERIFY(QQuickTest::qWaitForPolish(kindItem->window()));
        QTest::mouseClick(kindItem->window(), Qt::LeftButton, Qt::NoModifier,
                          kindItem->mapToScene(kindItem->boundingRect().center()).toPoint());
        QTRY_VERIFY(!itemNamed(content(tunnelsTab1), u"TableHeading/kind"_s));

        // 4. Tab 2 receives column updates live, and sorting tab 2 updates tab 1 live without losing columns.
        QVERIFY(manager_->activateTab(tunnelsTab2));
        QTRY_VERIFY(!itemNamed(content(tunnelsTab2), u"TableHeading/kind"_s));
        QTRY_VERIFY(itemNamed(content(tunnelsTab2), u"TableHeading/server"_s)->x()
                    < itemNamed(content(tunnelsTab2), u"TableHeading/listen"_s)->x());
        tunnels2->sortBy(u"server"_s, true);
        QCOMPARE(tunnels1->sortRole(), u"server"_s);
        QVERIFY(tunnels1->sortDescending());
        QVERIFY(manager_->closeTab(tunnelsTab1));
        QVERIFY(manager_->closeTab(tunnelsTab2));

        // 5. Reopen and verify restored heading order, non-first width, hidden column, and sort.
        QVERIFY(manager_->execute(u"ssh.tunnels"_s));
        const TabId tunnelsAgain = manager_->context().tab;
        QTRY_VERIFY(content(tunnelsAgain));
        auto* tunnelsRestored = qobject_cast<TunnelsPage*>(content(tunnelsAgain)->property("tunnels").value<QObject*>());
        QVERIFY(tunnelsRestored);
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QCOMPARE(tunnelsRestored->sortRole(), u"server"_s);
        QVERIFY(tunnelsRestored->sortDescending());
        QTRY_VERIFY(!itemNamed(content(tunnelsAgain), u"TableHeading/kind"_s));
        QQuickItem* restoredServer = itemNamed(content(tunnelsAgain), u"TableHeading/server"_s);
        QQuickItem* restoredListen = itemNamed(content(tunnelsAgain), u"TableHeading/listen"_s);
        QVERIFY(restoredServer && restoredListen);
        QVERIFY(restoredServer->x() < restoredListen->x());
        QVERIFY(qAbs(restoredServer->width() - resizedServer) < 2.0);
        QVERIFY(manager_->closeTab(tunnelsAgain));
    }

    // With zero sessions, EmptyNote offers a single action button wired to
    // sessions.new; when search yields no matches, that button is hidden.
    void emptyStateOffersNewSessionOnlyWithoutSearch()
    {
        configure("");
        auto* page = content(list_);
        auto* list = page->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 0);

        QQuickItem* emptyNew = nullptr;
        QTRY_VERIFY((emptyNew = itemNamed(page, u"SessionsEmptyNew"_s)) && emptyNew->isVisible());
        clickItem(emptyNew);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = dialog(u"SessionDialog"_s)));
        QTest::keyClick(editor, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"SessionDialog"_s));

        configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n");
        QTRY_VERIFY(list->property("count").toInt() > 0);
        QTRY_VERIFY(!emptyNew->isVisible());

        fill(list_, u"SessionsFilter"_s, u"zzz-no-such-session"_s);
        QTRY_COMPARE(list->property("count").toInt(), 0);
        QVERIFY(!emptyNew->isVisible());
    }

    // Prevents editing a tunnel after its target session was renamed (and another
    // took the old name) from silently rebinding to the wrong session, and fails
    // on "server" if the referenced session was deleted.
    void tunnelKeepsSessionIdAcrossRenameAndRejectsDeletedSession()
    {
        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString idA = store.add(u"srv"_s, SshTarget{.host = u"a.example"_s, .port = 22}, &error);
        QVERIFY2(!idA.isEmpty(), qPrintable(error));
        const QString refA = SessionCatalog::reference(idA);
        Tunnel tunnel{.name = u"App"_s, .server = refA, .forward = {.port = 18210, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        auto* tunnels = qobject_cast<TunnelsPage*>(content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->edit(tunnel.id);

        // Rename session A to "srv-renamed" and create session B with old name "srv".
        const auto beforeA = store.sessions().value(idA);
        auto renamedA = beforeA;
        renamedA.name = u"srv-renamed"_s;
        QVERIFY2(store.update(beforeA, renamedA, &error), qPrintable(error));
        const QString idB = store.add(u"srv"_s, SshTarget{.host = u"b.example"_s, .port = 22}, &error);
        QVERIFY2(!idB.isEmpty(), qPrintable(error));

        tunnels->change(u"name"_s, u"AppRenamed"_s);
        QVERIFY(tunnels->apply());
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].server, refA);

        // Delete session A and create session C with name "srv-renamed": apply must fail on "server".
        QVERIFY2(store.remove(idA, &error), qPrintable(error));
        const QString idC = store.add(u"srv-renamed"_s, SshTarget{.host = u"c.example"_s, .port = 22}, &error);
        QVERIFY2(!idC.isEmpty(), qPrintable(error));

        tunnels->change(u"name"_s, u"AppAfterDelete"_s);
        QVERIFY(!tunnels->apply());
        QCOMPARE(tunnels->problemField(), u"server"_s);
        QVERIFY(!tunnels->problem().isEmpty());
        QCOMPARE(ssh_->tunnels().store().tunnels()[tunnel.id].server, refA);
    }

    // Prevents dirty tunnel drafts from being silently discarded or allowing tab
    // switches when no confirmation dialog can be presented.
    void unsavedTunnelDraftStaysWhenDialogCannotOpen()
    {
        QString error;
        Tunnel first{.name = u"One"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18220}};
        Tunnel second{.name = u"Two"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18221}};
        QVERIFY2(ssh_->tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(second, &error), qPrintable(error));

        // A bare WindowManager has no QuickWorkspace presentation, so openDialog() returns 0.
        WindowManager bare;
        const WindowId bareWin = bare.createWindow();
        const TabId bareTab = bare.addTab(bareWin, {u"Tunnels"_s, u"tunnels"_s, {}});
        const PaneId barePane = bare.model().panes(bareTab).first();
        SharedTableState tableState(directory_->filePath(u"state/bare-runtime.json"_s), u"tunnels"_s, u"name"_s, {u"name"_s}, u"name"_s);
        TunnelsPage page(bare, ssh_->tunnels(), ssh_->catalog(), tableState, barePane);

        page.edit(first.id);
        page.change(u"name"_s, u"UnsavedEdit"_s);
        QVERIFY(page.dirty());

        // Switching to another tunnel, creating, or leaving keeps the dirty draft intact.
        page.edit(second.id);
        QCOMPARE(page.selected(), first.id);
        QCOMPARE(page.draft().value(u"name"_s).toString(), u"UnsavedEdit"_s);
        QVERIFY(page.dirty());

        page.create();
        QCOMPARE(page.selected(), first.id);
        QCOMPARE(page.draft().value(u"name"_s).toString(), u"UnsavedEdit"_s);

        page.leave();
        QVERIFY(page.editing());
        QCOMPARE(page.selected(), first.id);
        QVERIFY(page.dirty());

        bool proceeded = false;
        QVERIFY(!page.askToLeave([&] { proceeded = true; }));
        QVERIFY(!proceeded);
        QVERIFY(page.dirty());
    }

    // Prevents clearing the proxy password field from silently regenerating a
    // random password, and prevents secret-store read errors from inventing one.
    void clearingProxySecretStaysEmptyAndReadErrorFailsWithoutGenerating()
    {
        QString error;
        Tunnel proxy{.name = u"Proxy"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18230}, .password = true};
        proxy.forward.route.toThisComputer = true;
        QVERIFY2(ssh_->tunnels().save(proxy, u"keep-secret"_s, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        auto* tunnels = qobject_cast<TunnelsPage*>(content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->edit(proxy.id);
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), u"keep-secret"_s);

        // Clearing secret keeps it empty and fails validation on Apply without touching saved password.
        tunnels->change(u"secret"_s, QString());
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), QString());
        QVERIFY(tunnels->dirty());
        QVERIFY(!tunnels->apply());
        QCOMPARE(tunnels->problemField(), u"secret"_s);
        QCOMPARE(ssh_->tunnels().existingPassword(proxy.id, &error), u"keep-secret"_s);

        // Turning password off and back on repopulates the existing secret.
        tunnels->change(u"password"_s, false);
        tunnels->change(u"password"_s, true);
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), u"keep-secret"_s);

        // Secret-store read error reports the error instead of generating a replacement password.
        class FailingReadSecrets final : public SecretStore {
        public:
            std::optional<QString> read(const QString&, QString* err) const override
            {
                if (err) *err = u"Keychain locked."_s;
                return std::nullopt;
            }
            QStringList list(const QString&, QString*) const override { return {}; }
            bool write(const QString&, const QString&, QString*) override { return true; }
            void remove(const QString&) override {}
        };
        Tunnels isolated(directory_->filePath(u"user-failread"_s), std::make_unique<FailingReadSecrets>(), {});
        Tunnel plain{.name = u"NoPass"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18231}, .password = false};
        plain.forward.route.toThisComputer = true;
        QVERIFY2(isolated.store().save(plain, &error), qPrintable(error));
        SharedTableState state(directory_->filePath(u"state/failread.json"_s), u"tunnels"_s, u"name"_s, {u"name"_s}, u"name"_s);
        TunnelsPage isolatedPage(*manager_, isolated, ssh_->catalog(), state);
        isolatedPage.edit(plain.id);
        isolatedPage.change(u"password"_s, true);
        QCOMPARE(isolatedPage.draft().value(u"secret"_s).toString(), QString());
        QVERIFY(isolatedPage.problem().contains(u"Keychain locked"_s));
    }

    // Prevents sorting tunnels by dynamic columns (status/connections) from
    // going stale when a tunnel starts or stops.
    void tunnelsTableResortsWhenStatusChanges()
    {
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 port1 = hold1.serverPort();
        const quint16 port2 = hold2.serverPort();
        QVERIFY(port1 != port2);
        hold1.close();
        hold2.close();

        QString error;
        Tunnel alpha{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = port1}};
        Tunnel beta{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = port2}};
        QVERIFY2(ssh_->tunnels().store().save(alpha, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(beta, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        auto* tunnels = qobject_cast<TunnelsPage*>(content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->sortBy(u"status"_s, false);
        QCOMPARE(tunnels->idOf(0), alpha.id); // Both stopped; tiebreaker by name.

        // Starting Beta changes its status text ("Open" / traffic) and moves it ahead of Stopped Alpha.
        tunnels->toggle(beta.id);
        answer({});
        answer(u"secret"_s);
        QTRY_COMPARE(ssh_->tunnels().state(beta.id).step, Tunnels::State::Step::Open);
        QTRY_COMPARE(tunnels->idOf(0), beta.id);

        tunnels->toggle(beta.id);
        QTRY_COMPARE(ssh_->tunnels().state(beta.id).step, Tunnels::State::Step::Stopped);
        QTRY_COMPARE(tunnels->idOf(0), alpha.id);
    }

    // Prevents right-clicking a different tunnel while another tunnel has an
    // unapplied draft from opening the row menu for the old tunnel.
    void rightClickOtherTunnelWithDraftAsksWithoutOpeningMenu()
    {
        QString error;
        Tunnel alpha{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18240}};
        Tunnel beta{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18241}};
        QVERIFY2(ssh_->tunnels().store().save(alpha, &error), qPrintable(error));
        QVERIFY2(ssh_->tunnels().store().save(beta, &error), qPrintable(error));

        const TabId tab = manager_->addTab(window_, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(content(tab));
        click(tab, u"TableRow/Alpha"_s);
        fill(tab, u"TunnelName"_s, u"AlphaDirty"_s);

        auto* view = workspace_->window(window_);
        QQuickItem* betaRow = itemNamed(content(tab), u"TableRow/Beta"_s);
        auto* rowMenu = itemNamed(content(tab), u"TunnelsList"_s)->findChild<QObject*>(u"TunnelsRowMenu"_s);
        QVERIFY(view && betaRow && rowMenu && QQuickTest::qWaitForPolish(view));

        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, betaRow->mapToScene(betaRow->boundingRect().center()).toPoint());
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = dialog(u"UnsavedTunnelDialog"_s)));
        QVERIFY(!rowMenu->property("opened").toBool());
        // Neither the row menu nor a fallback pane context menu may open alongside the dialog.
        for (auto* w : QGuiApplication::topLevelWindows())
            QVERIFY(!(w->isVisible() && w->type() == Qt::Popup));

        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!dialog(u"UnsavedTunnelDialog"_s));
        QVERIFY(!rowMenu->property("opened").toBool());
        QCOMPARE(itemNamed(content(tab), u"TunnelName"_s)->property("text").toString(), u"AlphaDirty"_s);
    }

    // Prevents terminal.restartEnded from appearing enabled when no terminal has ended.
    void restartEndedEnabledOnlyWhenATerminalHasEnded()
    {
        const auto enabled = [this] {
            const Command* cmd = manager_->commands().find(u"terminal.restartEnded"_s);
            return cmd && (!cmd->enabled || cmd->enabled(manager_->context(window_)));
        };
        QVERIFY(!enabled());

        QVERIFY(ssh_->open(u"box"_s));
        const TabId tab = manager_->context().tab;
        answer({});
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        QVERIFY(!enabled());

        QVERIFY(manager_->execute(u"terminal.disconnect"_s));
        QTRY_VERIFY(!terminal(tab)->session().running());
        QVERIFY(enabled());

        QVERIFY(manager_->execute(u"terminal.restartEnded"_s));
        QTRY_VERIFY(terminal(tab)->session().running());
        QVERIFY(!enabled());
    }

    // Prevents sessions.show from opening a second Sessions tab when Sessions
    // already exists in an inactive split pane.
    void sessionsShowFocusesInactiveSplitPane()
    {
        const PaneId sessionsPane = manager_->model().tab(list_)->activePane;
        const PaneId sibling = manager_->splitPane(list_, sessionsPane, Placement::Right, {u"Keys"_s, u"keys"_s, {}});
        QVERIFY(manager_->focusPane(list_, sibling));
        QCOMPARE(manager_->context(window_).pane, sibling);
        const int tabsBefore = manager_->model().tabs().size();

        QVERIFY(manager_->execute(u"sessions.show"_s, {}, window_));
        QCOMPARE(manager_->model().tabs().size(), tabsBefore);
        QCOMPARE(manager_->context(window_).pane, sessionsPane);
    }

    // Prevents protected SSH config hosts from appearing editable in SessionsPage.
    void protectedHostShowsAsReadOnlyInSessionsList()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"managed"_s));
        QFile included(directory_->filePath(u"managed/hosts"_s));
        QVERIFY(included.open(QIODevice::WriteOnly));
        included.write("Host locked\n  HostName 127.0.0.1\n");
        included.close();
        configure("Include managed/*\nHost box\n  HostName 127.0.0.1\n");
        QVERIFY(manager_->settings().setValue(u"ssh.config.allowEditing"_s, true));
        QVERIFY(manager_->settings().setValue(u"ssh.config.protectedFiles"_s, QJsonArray{directory_->filePath(u"managed/*"_s)}));

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"locked"_s) >= 0 && !page->data(page->index(rowOf(u"locked"_s)), Qt::UserRole + 2).toString().isEmpty());
        QVERIFY(page->data(page->index(rowOf(u"box"_s)), Qt::UserRole + 2).toString().isEmpty());

        const auto enabled = [&](const QString& id) {
            const Command* cmd = manager_->commands().find(id);
            return cmd && (!cmd->enabled || cmd->enabled(manager_->context(window_)));
        };
        page->setCurrent(rowOf(u"locked"_s));
        QVERIFY(!enabled(u"sessions.edit"_s));
        QVERIFY(!enabled(u"sessions.renameHost"_s));
        QVERIFY(!enabled(u"sessions.delete"_s));

        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(enabled(u"sessions.edit"_s));
        QVERIFY(enabled(u"sessions.renameHost"_s));
        QVERIFY(enabled(u"sessions.delete"_s));
    }

    // Prevents --directory from being ignored on SSH or failing silently when a server cannot run startup commands.
    void commandLineDirectoryAppliesToSshAndExplainsFallback()
    {
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(manager_->settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        SshTestServer plainServer(directory_->filePath(u"plain_key"_s),
                                  SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Refuse});
        configure("StrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port())
                  + "\nHost plain\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(plainServer.port()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"plain"_s));

        StartupRequests requests(*manager_, *terminals_, *ssh_, *sessions_);
        using Kind = StartupOptions::Request::Kind;
        StartupOptions runOpts;
        runOpts.requests = {{Kind::Server, u"box"_s}};
        runOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(runOpts);
        answer(u"secret"_s);
        const TabId boxTab = manager_->context().tab;
        QTRY_VERIFY(text(boxTab).contains(u"/srv/www"_s));

        StartupOptions plainOpts;
        plainOpts.requests = {{Kind::Server, u"plain"_s}};
        plainOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(plainOpts);
        answer(u"secret"_s);
        const TabId plainTab = manager_->context().tab;
        QTRY_VERIFY(text(plainTab).contains(u"welcome"_s));
        QVERIFY(text(plainTab).contains(u"/srv/www"_s));

        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        StartupOptions telnetOpts;
        telnetOpts.requests = {{Kind::Server, u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())}};
        telnetOpts.remoteDirectory = u"/srv/www"_s;
        requests.open(telnetOpts);
        const auto* msg = itemNamed(workspace_->window(window_)->contentItem(), u"StatusPart/message"_s);
        QTRY_VERIFY(msg && !msg->property("text").toString().isEmpty());
    }

    // Prevents terminal.toggleBytes from missing the Terminal main menu or cluttering the pane context menu.
    void toggleBytesLivesInTerminalMenuNotContextMenu()
    {
        const Command* cmd = manager_->commands().find(u"terminal.toggleBytes"_s);
        QVERIFY(cmd);
        QCOMPARE(cmd->menuPath, QStringList{u"terminal"_s});
        QVERIFY(cmd->contextMenus.isEmpty());
    }

    // Prevents "Skip all" from prompting again for remaining pending logins or disturbing non-interactive sessions.
    void skipAllStopsPendingLoginsAndLeavesOtherSessionsAlone()
    {
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        const SshKey key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        const QString keyFile = directory_->filePath(u"id_ed25519"_s);
        QString keyError;
        QVERIFY2(key.save(keyFile, &keyError), qPrintable(keyError));
        SshTestServer openServer(directory_->filePath(u"open_key"_s),
                                 SshTestServer::Accepts{.publicKey = key.publicKey.text.section(u' ', 1).toLatin1(),
                                                        .commands = SshTestServer::Commands::Run});
        configure("StrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port())
                  + "\nHost open\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(openServer.port())
                  + "\n  IdentityFile \"" + keyFile.toUtf8() + "\"\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"open"_s));

        // Restore four tabs: a key-auth session queued last and three tabs needing a password.
        QVERIFY(manager_->settings().setValue(u"workbench.restoreSessions"_s, u"reconnect"_s));
        QVERIFY(manager_->settings().setValue(u"ssh.restore.maxConcurrent"_s, 2));
        WindowManager before;
        const WindowId w = before.createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        const TabId steady = before.addTab(w, {u"open"_s, u"terminal.ssh"_s, {{u"target"_s, u"open"_s}}});
        const TabId t1 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}}});
        const TabId t2 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}}});
        const TabId t3 = before.addTab(w, {u"you@box"_s, u"terminal.ssh"_s, {{u"target"_s, u"you@box"_s}}});
        connect(ssh_, &SshSetup::loginWaits, sessions_.get(), &SessionRestore::loginWaits);
        sessions_->during([&] { QVERIFY(manager_->restoreLayout(before.saveLayout()).ok); });

        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = dialog(u"SshQuestionDialog"_s)) && prompt->activeFocusItem());
        QQuickItem* skipAllButton = itemNamed(prompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));

        for (const TabId tab : {t1, t2, t3}) {
            QTRY_VERIFY(terminal(tab) && !terminal(tab)->session().running() && !terminal(tab)->session().waiting());
            QTRY_VERIFY(text(tab).contains(u"Enter"_s));
        }
        QTRY_VERIFY(text(steady).contains(u"size "_s));
        QVERIFY(terminal(steady)->session().running());
        QVERIFY(!dialog(u"SshQuestionDialog"_s));

        // Pressing Enter on a skipped terminal prompts again normally.
        QVERIFY(manager_->activateTab(t1));
        QTRY_VERIFY(workspace_->window(w) && content(t1)->hasActiveFocus());
        QTest::keyClick(workspace_->window(w), Qt::Key_Return);
        answer(u"secret"_s);
        QTRY_VERIFY(text(t1).contains(u"size "_s));
    }

    // Covers review #8: "Skip all" ignores file browser and tunnel login questions and keeps their order.
    void skipAllKeepsFilesAndTunnelLoginsInOrder()
    {
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        SshTestServer filesServer(directory_->filePath(u"files_key"_s),
                                  SshTestServer::Accepts{.password = "file-pw", .files = directory_->path()});
        SshTestServer tunnelServer(directory_->filePath(u"tunnel_key"_s),
                                   SshTestServer::Accepts{.password = "tunnel-pw"});
        configure("StrictHostKeyChecking no\n"
                  "Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n"
                  "Host filesbox\n  HostName 127.0.0.1\n  User filesuser\n  Port " + QByteArray::number(filesServer.port()) + "\n"
                  "Host tunbox\n  HostName 127.0.0.1\n  User tunuser\n  Port " + QByteArray::number(tunnelServer.port()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"tunbox"_s));

        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 freePort = free.serverPort();
        free.close();
        Tunnel tunnel{.name = u"Web"_s, .server = SessionCatalog::hostReference(u"tunbox"_s),
                      .forward = {.port = freePort, .route = {u"127.0.0.1"_s, 9}}};
        QString error;
        QVERIFY2(ssh_->tunnels().store().save(tunnel, &error), qPrintable(error));
        const auto stopTunnel = qScopeGuard([&] { ssh_->tunnels().stop(tunnel.id); });

        // Restore two SSH terminal logins concurrently so "Skip all" is offered on the first terminal prompt.
        QVERIFY(manager_->settings().setValue(u"workbench.restoreSessions"_s, u"reconnect"_s));
        WindowManager before;
        const WindowId w = before.createWindow(WindowKind::Workbench, {u"Order"_s, QSize(900, 600)});
        const TabId t1 = before.addTab(w, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, SessionCatalog::hostReference(u"box"_s)}}});
        const TabId t2 = before.addTab(w, {u"you@box"_s, u"terminal.ssh"_s, {{u"target"_s, SessionCatalog::hostReference(u"you@box"_s)}}});
        connect(ssh_, &SshSetup::loginWaits, sessions_.get(), &SessionRestore::loginWaits);
        sessions_->during([&] { QVERIFY(manager_->restoreLayout(before.saveLayout()).ok); });

        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = dialog(u"SshQuestionDialog"_s)) && prompt->activeFocusItem());

        // While the terminal dialog is open, queue a file browser login and then a tunnel login.
        const auto place = ssh_->files(SessionCatalog::hostReference(u"filesbox"_s));
        QVERIFY(place);
        std::atomic<bool> filesOpened = false;
        std::jthread filesThread([place, &filesOpened](std::stop_token stop) {
            FileError fileError;
            filesOpened = place->open(stop, &fileError) != nullptr;
        });
        QTRY_VERIFY(filesServer.authRequests() >= 1);
        QCoreApplication::processEvents();

        ssh_->tunnels().start(tunnel.id);
        QTRY_VERIFY(tunnelServer.authRequests() >= 1);
        QCoreApplication::processEvents();

        QQuickItem* skipAllButton = itemNamed(prompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s) != prompt);

        // Both SSH terminals are skipped/ended.
        for (const TabId tab : {t1, t2}) {
            QTRY_VERIFY(terminal(tab) && !terminal(tab)->session().running() && !terminal(tab)->session().waiting());
            QTRY_VERIFY(text(tab).contains(u"Enter"_s));
        }

        // File browser question appears next (order preserved) without a "Skip all" button.
        QQuickWindow* filesDialog = nullptr;
        QTRY_VERIFY((filesDialog = dialog(u"SshQuestionDialog"_s)) && filesDialog->activeFocusItem());
        QVERIFY2(filesDialog->title().contains(u"filesuser"_s), qPrintable(filesDialog->title()));
        {
            auto* discard = itemNamed(filesDialog->contentItem(), u"DialogDiscard"_s);
            QVERIFY(!discard || !discard->isVisible());
        }
        answer(u"file-pw"_s);
        QTRY_VERIFY(filesOpened.load());

        // Tunnel question follows (not cancelled, order preserved), also without "Skip all".
        QQuickWindow* tunnelDialog = nullptr;
        QTRY_VERIFY((tunnelDialog = dialog(u"SshQuestionDialog"_s)) && tunnelDialog->activeFocusItem());
        QVERIFY2(tunnelDialog->title().contains(u"tunuser"_s), qPrintable(tunnelDialog->title()));
        {
            auto* discard = itemNamed(tunnelDialog->contentItem(), u"DialogDiscard"_s);
            QVERIFY(!discard || !discard->isVisible());
        }
        answer(u"tunnel-pw"_s);
        QTRY_COMPARE(ssh_->tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);
    }

    // Covers review #9: clicking "Skip all" on a jump-host's follow-up prompt still reuses the already-entered
    // shared secret (passphrase) for both queued and late-arriving logins sharing that secret.
    void skipAllReusesSharedAnswerAcrossQueuedAndLateJumpLogins()
    {
        QVERIFY(manager_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        const SshKey sharedKey = SshKey::generate(SshKey::Algorithm::Ed25519, {}, "key-pass");
        const QString keyFile = directory_->filePath(u"id_ed25519_shared"_s);
        QString keyError;
        QVERIFY2(sharedKey.save(keyFile, &keyError), qPrintable(keyError));
        const QByteArray pubKey = sharedKey.publicKey.text.section(u' ', 1).toLatin1();

        SshTestServer jumpServer(directory_->filePath(u"jump_key"_s),
                                 SshTestServer::Accepts{.publicKey = pubKey});
        SshTestServer targetServer(directory_->filePath(u"target_key"_s),
                                   SshTestServer::Accepts{.password = "target-pw"});
        SshTestServer peerQueuedServer(directory_->filePath(u"peer1_key"_s),
                                       SshTestServer::Accepts{.publicKey = pubKey});
        SshTestServer peerLateServer(directory_->filePath(u"peer2_key"_s),
                                     SshTestServer::Accepts{.publicKey = pubKey});

        // Hold peerLate's TCP connection open until after "Skip all" so its passphrase question arrives late.
        QTcpServer gate;
        QVERIFY(gate.listen(QHostAddress::LocalHost));
        QTcpSocket* clientSide = nullptr;
        connect(&gate, &QTcpServer::newConnection, &gate, [&] {
            if (!clientSide)
                clientSide = gate.nextPendingConnection();
        });

        const QByteArray idLine = "  IdentityFile \"" + keyFile.toUtf8() + "\"\n  IdentitiesOnly yes\n";
        configure("StrictHostKeyChecking no\n"
                  "Host jump\n  HostName 127.0.0.1\n  User jumper\n  Port " + QByteArray::number(jumpServer.port()) + "\n" + idLine
                  + "Host behind\n  HostName 127.0.0.1\n  User inner\n  Port " + QByteArray::number(targetServer.port()) + "\n  ProxyJump jump\n  IdentitiesOnly yes\n"
                  + "Host peer1\n  HostName 127.0.0.1\n  User peer\n  Port " + QByteArray::number(peerQueuedServer.port()) + "\n" + idLine
                  + "Host peer2\n  HostName 127.0.0.1\n  User peer\n  Port " + QByteArray::number(gate.serverPort()) + "\n" + idLine
                  + "Host other\n  HostName 127.0.0.1\n  User stranger\n  Port " + QByteArray::number(server_->port()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"other"_s));

        // Open 4 tabs:
        // - behind (active -> prompts first for keyFile's passphrase on jump, then target-pw)
        // - peer1 (connects in parallel -> its keyFile passphrase question is queued in SshSetup::questions_)
        // - other (connects in parallel -> its unknown-password question is queued in SshSetup::questions_)
        // - peer2 (connects via gate -> its loginId <= skipThrough_, but its keyFile question arrives LATE after Skip all)
        QSet<PaneId> waitingPanes;
        const auto waitConn = connect(ssh_, &SshSetup::loginWaits, this, [&](PaneId pane) { waitingPanes.insert(pane); });
        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"behind"_s)));
        const TabId behindTab = manager_->context().tab;
        QQuickWindow* firstPrompt = nullptr;
        QTRY_VERIFY((firstPrompt = dialog(u"SshQuestionDialog"_s)) && firstPrompt->activeFocusItem());

        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"peer1"_s)));
        const TabId peerQueuedTab = manager_->context().tab;
        const PaneId peerQueuedPane = manager_->model().panes(peerQueuedTab).first();
        QTRY_VERIFY(waitingPanes.contains(peerQueuedPane));

        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"other"_s)));
        const TabId otherTab = manager_->context().tab;
        const PaneId otherPane = manager_->model().panes(otherTab).first();
        QTRY_VERIFY(waitingPanes.contains(otherPane));

        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"peer2"_s)));
        const TabId peerLateTab = manager_->context().tab;
        QTRY_VERIFY(clientSide != nullptr);
        disconnect(waitConn);

        // Answer key-pass -> behindTab logs into jump, keeps turn_, and asks for targetServer's password.
        firstPrompt->requestActivate();
        answer(u"key-pass"_s);

        QQuickWindow* secondPrompt = nullptr;
        QTRY_VERIFY((secondPrompt = dialog(u"SshQuestionDialog"_s)) && secondPrompt->activeFocusItem());
        QQuickItem* skipAllButton = itemNamed(secondPrompt->contentItem(), u"DialogDiscard"_s);
        QVERIFY(skipAllButton && skipAllButton->isVisible());
        clickItem(skipAllButton);
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));

        // behindTab and otherTab are skipped; queued peer1 reuses held key-pass without prompting.
        for (const TabId skippedTab : {behindTab, otherTab}) {
            QTRY_VERIFY(terminal(skippedTab) && !terminal(skippedTab)->session().running() && !terminal(skippedTab)->session().waiting());
            QTRY_VERIFY(text(skippedTab).contains(u"Enter"_s));
        }
        QTRY_VERIFY(text(peerQueuedTab).contains(u"size "_s));
        QVERIFY(terminal(peerQueuedTab)->session().running());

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
        QTRY_VERIFY(text(peerLateTab).contains(u"size "_s));
        QVERIFY(terminal(peerLateTab)->session().running());
        QVERIFY(!dialog(u"SshQuestionDialog"_s));
    }

    // Covers review #22 & extra A: tests real SSH drop MIME formatting directly (remote SFTP paths, local URLs,
    // POSIX quoting, and full-drop rejection on C0/DEL/C1 control characters including Ctrl+C and ESC).
    void formatsSshDroppedFilesAndRejectsControlCharacters()
    {
        const auto setRemoteMime = [](QMimeData& mime, const QString& place, const QStringList& paths) {
            QJsonArray encoded;
            for (const QString& path : paths)
                encoded.append(FilePath{path.toUtf8()}.encoded());
            mime.setData(FilesPage::dragType, QJsonDocument(QJsonObject{{u"place"_s, place}, {u"paths"_s, encoded}}).toJson(QJsonDocument::Compact));
        };

        // Remote SFTP paths take precedence over local URLs and are POSIX-quoted.
        {
            QMimeData mime;
            setRemoteMime(mime, u"host::prod"_s, {u"/var/log/syslog"_s, u"/var/log/my app's.log"_s});
            mime.setUrls({QUrl::fromLocalFile(u"C:/ignored/file.txt"_s)});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.rejected.isEmpty());
            QCOMPARE(result.text, u"/var/log/syslog '/var/log/my app'\\''s.log'"_s);
        }

        // Local file URLs (or FilesPage drag from local place) format local paths with POSIX quoting.
        {
            QMimeData mime;
            setRemoteMime(mime, LocalPlace::localId, {u"C:/work/a.txt"_s});
            mime.setUrls({QUrl::fromLocalFile(u"C:/Users/me/my file.txt"_s)});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.rejected.isEmpty());
            QCOMPARE(result.text, u"'C:\\Users\\me\\my file.txt'"_s);
        }

        // Any C0, DEL, or C1 control character in any dropped path rejects the entire drop.
        for (const QString& bad : {u"/tmp/a\x03;rm -rf /"_s, u"/tmp/a\nb"_s, u"/tmp/a\x1b[2Jb"_s,
                                   u"/tmp/a\x7f" u"b"_s, QString(u"/tmp/a"_s) + QChar(0x85) + u"b"_s,
                                   QString(u"/tmp/a"_s) + QChar(0x9b) + u"2J"_s}) {
            QMimeData mime;
            setRemoteMime(mime, u"host::prod"_s, {u"/tmp/clean.txt"_s, bad});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.text.isEmpty());
            QVERIFY(!result.rejected.isEmpty());
        }
    }

    void matchesAndSortsSavedCredentialsForCurrentHost()
    {
        QVERIFY(SshSetup::credentialMatchesHost(u"password/alice@prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(SshSetup::credentialMatchesHost(u"password/alice@PROD.EXAMPLE:22"_s, u"prod.example"_s, 22));
        QVERIFY(SshSetup::credentialMatchesHost(u"password/root@::1:2222"_s, u"::1"_s, 2222));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@prod.example:2222"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@sub.prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@other.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"passphrase/alice@prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/@prod.example:22"_s, u"prod.example"_s, 22));

        const QStringList all{
            u"password/zoe@prod.example:22"_s,
            u"password/alice@other.example:22"_s,
            u"password/dev@prod.example:22"_s,
            u"password/bob@prod.example:22"_s,
            u"password/dev@prod.example:2222"_s,
            u"passphrase/key1"_s,
        };
        const auto listed = SshSetup::savedCredentialsForHost(all, u"prod.example"_s, 22, u"dev"_s);
        QCOMPARE(listed.size(), 3);
        // Current user first, remaining users sorted alphabetically.
        QCOMPARE(listed.at(0).label, u"dev@prod.example"_s);
        QCOMPARE(listed.at(1).label, u"bob@prod.example"_s);
        QCOMPARE(listed.at(2).label, u"zoe@prod.example"_s);

        const auto customPort = SshSetup::savedCredentialsForHost(all, u"prod.example"_s, 2222, {});
        QCOMPARE(customPort.size(), 1);
        QCOMPARE(customPort.first().label, u"dev@prod.example:2222"_s);
    }

    void autocompleteShellIntegrationInjectsAndFallsBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<int>("commandsBehavior");
        QTest::addColumn<bool>("expectExec");
        QTest::newRow("detect does not inject when global shell integration is off")
            << u"detect"_s << int(SshTestServer::Commands::Run) << false;
        QTest::newRow("inject starts remote shell via exec")
            << u"inject"_s << int(SshTestServer::Commands::Run) << true;
        QTest::newRow("inject falls back cleanly when exec is refused")
            << u"inject"_s << int(SshTestServer::Commands::Refuse) << true;
        QTest::newRow("inject falls back cleanly when exec fails")
            << u"inject"_s << int(SshTestServer::Commands::Fail) << true;
        QTest::newRow("inject falls back cleanly when exec hangs up")
            << u"inject"_s << int(SshTestServer::Commands::HangUp) << true;
    }

    void autocompleteShellIntegrationInjectsAndFallsBack()
    {
        QFETCH(QString, mode);
        QFETCH(int, commandsBehavior);
        QFETCH(bool, expectExec);

        TerminalAutocomplete::declareSettings(manager_->settings());
        TerminalAutocomplete autocomplete(*manager_, *workspace_, QuickWorkspace::engine(),
                                          directory_->filePath(u"history"_s));
        terminals_->setAutocomplete(&autocomplete);
        ssh_->setAutocomplete(&autocomplete);
        const auto detach = qScopeGuard([&] {
            terminals_->setAutocomplete(nullptr);
            ssh_->setAutocomplete(nullptr);
        });

        std::atomic<int> execCount = 0;
        SshTestServer testServer(directory_->filePath(u"ac_host_key"_s),
                                 SshTestServer::Accepts{
                                     .password = "secret",
                                     .commands = SshTestServer::Commands(commandsBehavior),
                                     .execRequests = &execCount,
                                 });
        configure("StrictHostKeyChecking no\nHost acbox\n  HostName 127.0.0.1\n  User me\n  Port "
                  + QByteArray::number(testServer.port()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"acbox"_s));

        QVERIFY(manager_->settings().setValue(u"ssh.detectSystem"_s, false));
        QVERIFY(manager_->settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QVERIFY(manager_->settings().setValue(u"terminal.autocomplete.enabled"_s, true));
        QVERIFY(manager_->settings().setValue(u"terminal.autocomplete.shellIntegration"_s, mode));

        QVERIFY(ssh_->open(u"acbox"_s));
        const TabId tab = manager_->context().tab;
        answer(u"secret"_s);
        QTRY_VERIFY(text(tab).contains(u"size "_s));
        QVERIFY(terminal(tab)->session().running());
        QCOMPARE(execCount.load() > 0, expectExec);
        if (commandsBehavior == int(SshTestServer::Commands::Run))
            QCOMPARE(text(tab).contains(u"MUXORA_ENVIRONMENT"_s), expectExec);
        QVERIFY(manager_->closeTab(tab));
    }

    // Prevents session sorting (name / recent) and favorites-first ordering from
    // falling out of sync with recent usage or failing to persist across tabs.
    void sortsSessionsByNameAndRecentWithFavoritesFirst()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        const QByteArray port = QByteArray::number(silent.serverPort());
        configure("Host zeta\nHost alpha\nHost beta\nHost *\n  HostName 127.0.0.1\n  Port " + port + "\n");
        QTRY_COMPARE(ssh_->catalog().hosts().names(), (QStringList{u"zeta"_s, u"alpha"_s, u"beta"_s}));

        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString zId = store.add(u"Zulu"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString mId = store.add(u"Mid"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString aId = store.add(u"Alpha"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!zId.isEmpty() && !mId.isEmpty() && !aId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.id = zId}, {.id = mId}, {.id = aId}}, &error), qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto namesIn = [&] {
            QStringList list;
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole).toString() != u"group"_s)
                    list << page->data(page->index(i), Qt::UserRole + 1).toString();
            }
            return list;
        };
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_COMPARE(namesIn(), (QStringList{u"Zulu"_s, u"Mid"_s, u"Alpha"_s, u"zeta"_s, u"alpha"_s, u"beta"_s}));

        // Favorite Zulu and beta; both move to the front of their groups even in default order.
        page->setCurrent(rowOf(u"Alpha"_s));
        QVERIFY(manager_->execute(u"sessions.favorite"_s));
        page->setCurrent(rowOf(u"beta"_s));
        QVERIFY(manager_->execute(u"sessions.favorite"_s));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Zulu"_s, u"Mid"_s, u"beta"_s, u"zeta"_s, u"alpha"_s}));

        // Sort by name through the toolbar menu: favorites stay first, remaining items sort alphabetically.
        auto* view = workspace_->window(window_);
        QVERIFY(view && QTest::qWaitForWindowActive(view) && QQuickTest::qWaitForPolish(view));
        click(list_, u"SessionsSort"_s);
        auto* sortMenu = itemNamed(content(list_), u"SessionsSort"_s)->findChild<QObject*>(u"SessionsSortMenu"_s);
        QVERIFY(sortMenu);
        QTRY_VERIFY(sortMenu->property("opened").toBool());
        auto* nameItem = itemNamed(sortMenu->property("contentItem").value<QQuickItem*>(), u"SessionsSort/name"_s);
        QTRY_VERIFY(nameItem && nameItem->window() && QQuickTest::qWaitForPolish(nameItem->window()));
        QTest::mouseClick(nameItem->window(), Qt::LeftButton, Qt::NoModifier,
                          nameItem->mapToScene(nameItem->boundingRect().center()).toPoint());
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Mid"_s, u"Zulu"_s, u"beta"_s, u"alpha"_s, u"zeta"_s}));

        // Open Zulu and zeta (after Mid and alpha alphabetically), then sort by recently used.
        QVERIFY(ssh_->open(SessionCatalog::reference(zId)));
        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"zeta"_s)));
        QVERIFY(manager_->activateTab(list_));
        QVERIFY(manager_->execute(u"sessions.sort"_s, {{u"order"_s, u"recent"_s}}));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Zulu"_s, u"Mid"_s, u"beta"_s, u"zeta"_s, u"alpha"_s}));

        // Reconstructing SshSetup from the same state directory proves runtime.json persistence.
        {
            WindowManager reopenedManager;
            QuickWorkspace reopenedWorkspace(reopenedManager);
            TerminalSetup::declareSettings(reopenedManager.settings());
            SshSetup::declareSettings(reopenedManager.settings());
            auto* reopenedTerminals = new TerminalSetup(reopenedManager, reopenedWorkspace, {}, directory_->filePath(u"user"_s));
            auto* reopenedSsh = new SshSetup(reopenedManager, reopenedWorkspace, *reopenedTerminals, QuickWorkspace::engine(),
                                             directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
            reopenedWorkspace.setContentFactory([reopenedTerminals, reopenedSsh](const TabOptions& tab, PaneId pane) {
                if (QQuickItem* local = reopenedTerminals->create(tab, pane))
                    return local;
                return reopenedSsh->create(tab, pane);
            });
            const WindowId reopenedWin = reopenedManager.createWindow(WindowKind::Workbench, {u"Reopened"_s, QSize(700, 500)});
            const TabId reopenedTab = reopenedManager.addTab(reopenedWin, {u"Sessions"_s, u"sessions"_s, {}});
            QQuickItem* reopenedContent = nullptr;
            QTRY_VERIFY((reopenedContent = reopenedWorkspace.content(reopenedManager.model().panes(reopenedTab).first())));
            auto* reopenedPage = qobject_cast<SessionsPage*>(reopenedContent->property("sessions").value<QObject*>());
            QVERIFY(reopenedPage);
            QCOMPARE(reopenedPage->sortOrder(), u"recent"_s);
        }

        // Clearing recent servers via ssh.recentServers = 0 refreshes an already-open recent-sorted list
        // back to alphabetical tie-breaking (Mid before Zulu, alpha before zeta).
        QVERIFY(manager_->settings().setValue(u"ssh.recentServers"_s, 0));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Mid"_s, u"Zulu"_s, u"beta"_s, u"alpha"_s, u"zeta"_s}));
    }

    // Prevents dragging a session onto a folder or back to root from failing,
    // committing after Escape, or breaking while sorted by name.
    void dragsSessionIntoFolderAndCancelsOnEscape()
    {
        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString webId = store.add(u"Web"_s, SshTarget{.host = u"web.example"_s}, &error);
        const QString dbId = store.add(u"Db"_s, SshTarget{.host = u"db.example"_s}, &error);
        QVERIFY2(!webId.isEmpty() && !dbId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Work"_s}, {.id = webId}, {.id = dbId}}, &error), qPrintable(error));

        auto* view = workspace_->window(window_);
        QVERIFY(view && QTest::qWaitForWindowActive(view));
        auto* listView = content(list_)->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(listView);
        QQuickItem* webRow = nullptr;
        QQuickItem* workRow = nullptr;
        QTRY_VERIFY((webRow = itemNamed(content(list_), u"Session-Web"_s))
                    && (workRow = itemNamed(content(list_), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));

        const auto centerOf = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };
        const QPoint fromWeb = centerOf(webRow);
        const QPoint overWork = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromWeb);
        QTest::mouseMove(view, (fromWeb + overWork) / 2);
        QTest::mouseMove(view, overWork);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overWork);
        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), webId).first(1)), QStringList{u"Work"_s});

        // Escape mid-drag cancels moving Db into Work (verify drag is actually active first).
        QQuickItem* dbRow = nullptr;
        QTRY_VERIFY((dbRow = itemNamed(content(list_), u"Session-Db"_s))
                    && (workRow = itemNamed(content(list_), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromDb = centerOf(dbRow);
        const QPoint overWorkAgain = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromDb);
        QTest::mouseMove(view, (fromDb + overWorkAgain) / 2);
        QTest::mouseMove(view, overWorkAgain);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overWorkAgain);
        QCOMPARE(session_tree::find(store.tree(), dbId).size(), 1);

        // Dragging Web onto the Muxora group header moves it back out to the root.
        QQuickItem* groupRow = nullptr;
        QTRY_VERIFY((webRow = itemNamed(content(list_), u"Session-Web"_s))
                    && (groupRow = itemNamed(content(list_), u"Session-Sessions of Muxora"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromNested = centerOf(webRow);
        const QPoint overRoot = centerOf(groupRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromNested);
        QTest::mouseMove(view, (fromNested + overRoot) / 2);
        QTest::mouseMove(view, overRoot);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overRoot);
        QTRY_COMPARE(session_tree::find(store.tree(), webId).size(), 1);

        // Dragging Db into Work also succeeds while sorted by name.
        QVERIFY(manager_->execute(u"sessions.sort"_s, {{u"order"_s, u"name"_s}}));
        QTRY_VERIFY((dbRow = itemNamed(content(list_), u"Session-Db"_s))
                    && (workRow = itemNamed(content(list_), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromSortedDb = centerOf(dbRow);
        const QPoint overSortedWork = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromSortedDb);
        QTest::mouseMove(view, (fromSortedDb + overSortedWork) / 2);
        QTest::mouseMove(view, overSortedWork);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overSortedWork);
        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), dbId).first(1)), QStringList{u"Work"_s});
    }

    // Prevents same-name sibling folders from sharing collapse/selection state,
    // dragging a collapsed folder from losing selection or re-expanding, or
    // grab cancellation / touch drag from committing a move.
    void handlesSameNameFoldersCollapsedDragAndGrabCancel()
    {
        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString firstId = store.add(u"First"_s, SshTarget{.host = u"first.example"_s}, &error);
        const QString secondId = store.add(u"Second"_s, SshTarget{.host = u"second.example"_s}, &error);
        QVERIFY2(!firstId.isEmpty() && !secondId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Work"_s, .children = {{.id = firstId}}},
                                {.name = u"Work"_s, .children = {{.id = secondId}}},
                                {.name = u"Archive"_s}},
                               &error),
                 qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        auto* listView = content(list_)->findChild<QQuickItem*>(u"SessionsList"_s);
        auto* view = workspace_->window(window_);
        QVERIFY(page && listView && view && QTest::qWaitForWindowActive(view));

        const auto rowOf = [&](const QString& name, int occurrence = 0) {
            int seen = 0;
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name) {
                    if (seen++ == occurrence)
                        return i;
                }
            }
            return -1;
        };
        const auto itemAt = [&](int row) -> QQuickItem* {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(listView, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, row));
            return item;
        };
        const auto centerOf = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };

        QTRY_VERIFY(rowOf(u"Work"_s, 0) >= 0 && rowOf(u"Work"_s, 1) >= 0 && rowOf(u"Archive"_s) >= 0);

        // Collapsing the first Work leaves the second Work expanded.
        page->setCurrent(rowOf(u"Work"_s, 0));
        page->activate();
        QTRY_COMPARE(rowOf(u"First"_s), -1);
        QVERIFY(rowOf(u"Second"_s) >= 0);

        // Selecting the second Work and coloring / refreshing keeps selection on the second Work.
        const int secondWork = rowOf(u"Work"_s, 1);
        page->setCurrent(secondWork);
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, u"red"_s}}));
        QTRY_COMPARE(store.tree().at(1).color, u"red"_s);
        QCOMPARE(store.tree().at(0).color, QString());
        QCOMPARE(page->current(), rowOf(u"Work"_s, 1));

        // Collapse the second Work, then drag it into Archive: it stays collapsed and selected.
        page->activate();
        QTRY_COMPARE(rowOf(u"Second"_s), -1);
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QQuickItem* secondWorkItem = itemAt(rowOf(u"Work"_s, 1));
        QQuickItem* archiveItem = itemAt(rowOf(u"Archive"_s));
        QVERIFY(secondWorkItem && archiveItem);
        const QPoint fromSecondWork = centerOf(secondWorkItem);
        const QPoint overArchive = centerOf(archiveItem);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromSecondWork);
        QTest::mouseMove(view, (fromSecondWork + overArchive) / 2);
        QTest::mouseMove(view, overArchive);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overArchive);

        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                     (QStringList{u"Archive"_s, u"Work"_s}));
        QCOMPARE(rowOf(u"Second"_s), -1); // Collapsed state preserved after drag.
        const int movedWorkRow = rowOf(u"Work"_s, 1);
        QVERIFY(movedWorkRow >= 0);
        QCOMPARE(page->current(), movedWorkRow);
        QCOMPARE(page->data(page->index(movedWorkRow), Qt::UserRole + 3).toInt(), 1); // Depth inside Archive.
        QCOMPARE(page->data(page->index(movedWorkRow), Qt::UserRole + 4).toBool(), false); // Still closed.

        // Losing grab/activation mid-drag cancels without committing a drop.
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QQuickItem* movedWorkItem = itemAt(movedWorkRow);
        QQuickItem* groupItem = itemNamed(content(list_), u"Session-Sessions of Muxora"_s);
        QVERIFY(movedWorkItem && groupItem);
        const QPoint fromMoved = centerOf(movedWorkItem);
        const QPoint overRoot = centerOf(groupItem);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromMoved);
        QTest::mouseMove(view, (fromMoved + overRoot) / 2);
        QTest::mouseMove(view, overRoot);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QVERIFY(manager_->execute(u"ssh.connect"_s));
        QTRY_VERIFY(picker(u"ConnectPicker"_s));
        QTRY_COMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overRoot);
        QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Escape);
        QTRY_VERIFY(!picker(u"ConnectPicker"_s));
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                 (QStringList{u"Archive"_s, u"Work"_s}));

        // Touch drag on the list must not start a session drag.
        QVERIFY(QTest::qWaitForWindowActive(view) && QQuickTest::qWaitForPolish(view));
        auto* touch = QTest::createTouchDevice();
        QTest::touchEvent(view, touch).press(0, fromMoved);
        QTest::touchEvent(view, touch).move(0, (fromMoved + overRoot) / 2);
        QTest::touchEvent(view, touch).move(0, overRoot);
        QCOMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::touchEvent(view, touch).release(0, overRoot);
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                 (QStringList{u"Archive"_s, u"Work"_s}));
    }

    // Prevents special SSH config aliases (leading '-', ':', '@') from crashing
    // list refresh, Quick Connect, or Copy, or writing overrides onto another host.
    void specialSshAliasesWorkSafelyFromSessionsList()
    {
        configure("Host -weird\n  HostName 10.9.8.7\n"
                  "Host box\n  HostName 127.0.0.1\n"
                  "Host box:2222\n  HostName 10.0.0.2\n");
        QTRY_COMPARE(ssh_->catalog().hosts().names(), (QStringList{u"-weird"_s, u"box"_s, u"box:2222"_s}));

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"-weird"_s) >= 0 && rowOf(u"box"_s) >= 0 && rowOf(u"box:2222"_s) >= 0);

        // Quick Connect opens cleanly when -weird is in the catalog.
        QVERIFY(manager_->execute(u"ssh.connect"_s));
        QTRY_VERIFY(picker(u"ConnectPicker"_s));
        QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Escape);
        QTRY_VERIFY(!picker(u"ConnectPicker"_s));

        // Details, Copy (reports status without crashing), and Settings work on -weird.
        page->setCurrent(rowOf(u"-weird"_s));
        QVERIFY(manager_->execute(u"sessions.hostDetails"_s));
        QQuickWindow* details = nullptr;
        QTRY_VERIFY((details = dialog(u"HostDetailsDialog"_s)));
        QCOMPARE(itemNamed(details->contentItem(), u"alias"_s)->property("text").toString(), u"-weird"_s);
        QTest::keyClick(details, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"HostDetailsDialog"_s));

        QVERIFY(manager_->execute(u"sessions.copy"_s));
        QVERIFY(!dialog(u"SessionDialog"_s));
        const auto* win = workspace_->window(window_);
        QTRY_VERIFY(itemNamed(win->contentItem(), u"StatusPart/message"_s)->property("text").toString().contains(u"-weird"_s));

        QVERIFY(manager_->execute(u"sessions.settings"_s));
        const TabId weirdSettings = manager_->context().tab;
        QQuickItem* settingsView = nullptr;
        QTRY_VERIFY((settingsView = content(weirdSettings)) && settingsView->objectName() == u"ContentSettingsPage"_s);
        QQuickItem* titleControl = nullptr;
        QTRY_VERIFY((titleControl = itemNamed(settingsView, u"SettingControl/terminal.tabTitle"_s)));
        clickItem(titleControl);
        QTRY_VERIFY(titleControl->hasActiveFocus());
        QTest::keyClick(workspace_->window(window_), Qt::Key_A, Qt::ControlModifier);
        type(workspace_->window(window_), u"Weird ${profile}"_s);
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        QTRY_COMPARE(ssh_->catalog().hostSettings(u"-weird"_s).value(u"terminal.tabTitle"_s).toString(), u"Weird ${profile}"_s);
        QVERIFY(manager_->closeTab(weirdSettings));

        // Favoriting and coloring box:2222 updates only box:2222 and leaves box untouched.
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"box:2222"_s));
        QVERIFY(manager_->execute(u"sessions.favorite"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, u"red"_s}}));
        QTRY_VERIFY(ssh_->catalog().hostFavorite(u"box:2222"_s));
        QCOMPARE(ssh_->catalog().hostColor(u"box:2222"_s), u"red"_s);
        QVERIFY(!ssh_->catalog().hostFavorite(u"box"_s));
        QCOMPARE(ssh_->catalog().hostColor(u"box"_s), QString());
    }

    // Prevents session, folder, and host tag colors from failing to show on
    // rows, inherit from a folder, or color opened terminal tabs.
    void tagColorsShowInListAndApplyToOpenedTabs()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        configure("Host box\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"box"_s));

        QString error;
        AppSessionStore& store = ssh_->catalog().sessions();
        const QString nestedId = store.add(u"Nested"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString ownId = store.add(u"Own"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!nestedId.isEmpty() && !ownId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Prod"_s, .children = {{.id = nestedId}, {.id = ownId}}}}, &error), qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Prod"_s) >= 0 && rowOf(u"Nested"_s) >= 0 && rowOf(u"Own"_s) >= 0);

        // Set folder Prod to red via picker, session Own to blue via argument, and host box to green.
        page->setCurrent(rowOf(u"Prod"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s));
        QQuickWindow* colors = nullptr;
        QTRY_VERIFY((colors = picker(u"ColorPicker"_s)));
        type(colors, u"Red"_s);
        QTest::keyClick(colors, Qt::Key_Return);
        QTRY_VERIFY(!picker(u"ColorPicker"_s));
        QTRY_VERIFY(itemNamed(content(list_), u"SessionColor-Prod"_s)->isVisible());

        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, u"blue"_s}}));
        QTRY_VERIFY(itemNamed(content(list_), u"SessionColor-Own"_s)->isVisible());
        QVERIFY(!itemNamed(content(list_), u"SessionColor-Nested"_s)->isVisible());

        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, u"green"_s}}));
        QTRY_VERIFY(itemNamed(content(list_), u"SessionColor-box"_s)->isVisible());

        // Unknown color ID is rejected.
        QVERIFY(!manager_->execute(u"sessions.color"_s, {{u"color"_s, u"no-such-color"_s}}));

        // Opening Nested inherits folder Prod's red; Own uses blue; box uses green.
        QVERIFY(ssh_->open(SessionCatalog::reference(nestedId)));
        QCOMPARE(manager_->model().tab(manager_->context().tab)->colorId, u"red"_s);
        QVERIFY(ssh_->open(SessionCatalog::reference(ownId)));
        QCOMPARE(manager_->model().tab(manager_->context().tab)->colorId, u"blue"_s);
        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(manager_->model().tab(manager_->context().tab)->colorId, u"green"_s);

        // Clearing host box's color hides its dot and opens tabs with default color.
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, QString()}}));
        QTRY_VERIFY(!itemNamed(content(list_), u"SessionColor-box"_s)->isVisible());
        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(manager_->model().tab(manager_->context().tab)->colorId, QString());

        // Custom color preset with id "default" selects that color instead of clearing.
        QJsonArray customColors = manager_->settings().value(u"tabs.colors"_s).toArray();
        QVERIFY(!customColors.isEmpty());
        QJsonObject defaultPreset = customColors.first().toObject();
        defaultPreset.insert(u"id"_s, u"default"_s);
        defaultPreset.insert(u"name"_s, u"Slate"_s);
        customColors.prepend(defaultPreset);
        QVERIFY(manager_->settings().setValue(u"tabs.colors"_s, customColors));
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s));
        QTRY_VERIFY((colors = picker(u"ColorPicker"_s)));
        type(colors, u"Slate"_s);
        QTest::keyClick(colors, Qt::Key_Return);
        QTRY_VERIFY(!picker(u"ColorPicker"_s));
        QTRY_COMPARE(ssh_->catalog().hostColor(u"box"_s), u"default"_s);
        QTRY_VERIFY(itemNamed(content(list_), u"SessionColor-box"_s)->isVisible());
        QVERIFY(ssh_->open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(manager_->model().tab(manager_->context().tab)->colorId, u"default"_s);
    }

    // Prevents per-content settings editing from breaking across app sessions,
    // read-only SSH config hosts, and local terminal profiles, or failing on
    // manual default-restore, context-menu reset, protocol change, hidden local
    // live updates, or external file conflict.
    void editsPerContentSettingsForSessionHostAndLocalInSharedPage()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        configure("Host box\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n");
        QTRY_VERIFY(ssh_->catalog().hosts().names().contains(u"box"_s));
        QVERIFY(!manager_->settings().value(u"ssh.config.allowEditing"_s).toBool());

        QString error;
        const QString sessionId = ssh_->catalog().sessions().add(u"Web"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));
        terminals_->profiles().setExtraDetected({{u"cmd"_s, u"Command Prompt"_s, u"cmd.exe"_s}});

        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Web"_s) >= 0 && rowOf(u"box"_s) >= 0 && rowOf(u"Command Prompt"_s) >= 0);

        // Open a terminal for session Web first to verify live application of settings.
        QVERIFY(ssh_->open(SessionCatalog::reference(sessionId)));
        const TabId webTerminalTab = manager_->context().tab;
        QTRY_VERIFY(terminal(webTerminalTab));

        const QString globalTitle = manager_->settings().value(u"terminal.tabTitle"_s).toString();
        const auto editTabTitleAndReset = [&](const QString& rowName, const QString& newTitle,
                                              const std::function<QJsonObject()>& readStored,
                                              bool expectSshPage, TabId* outTab = nullptr) {
            QVERIFY(manager_->activateTab(list_));
            page->setCurrent(rowOf(rowName));
            QVERIFY(manager_->execute(u"sessions.settings"_s));
            const TabId settingsTab = manager_->context().tab;
            if (outTab)
                *outTab = settingsTab;
            QVERIFY(settingsTab != list_);
            QQuickItem* settingsView = nullptr;
            QTRY_VERIFY((settingsView = content(settingsTab)) && settingsView->width() > 0 && settingsView->height() > 0);
            QCOMPARE(settingsView->objectName(), u"ContentSettingsPage"_s);
            QVERIFY(QQuickTest::qWaitForPolish(workspace_->window(window_)));
            QTRY_VERIFY(itemNamed(settingsView, u"SettingsPage/terminal"_s));
            QCOMPARE(itemNamed(settingsView, u"SettingsPage/ssh"_s) != nullptr, expectSshPage);

            // Re-running sessions.settings focuses the same tab instead of duplicating it.
            const int tabsBefore = manager_->model().tabs().size();
            QVERIFY(manager_->activateTab(list_));
            page->setCurrent(rowOf(rowName));
            QVERIFY(manager_->execute(u"sessions.settings"_s));
            QCOMPARE(manager_->context().tab, settingsTab);
            QCOMPARE(manager_->model().tabs().size(), tabsBefore);

            QObject* settingsModel = settingsView->property("page").value<QObject*>();
            QVERIFY(settingsModel);
            QQuickItem* titleControl = nullptr;
            QTRY_VERIFY((titleControl = itemNamed(settingsView, u"SettingControl/terminal.tabTitle"_s)));
            QQuickWindow* view = workspace_->window(window_);
            const auto setTitleField = [&](const QString& text) {
                clickItem(titleControl);
                QTRY_VERIFY(titleControl->hasActiveFocus());
                QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
                type(view, text);
                QTest::keyClick(view, Qt::Key_Return);
            };
            int settingIndex = -1;
            const QVariantList sections = settingsModel->property("sections").toList();
            for (const QVariant& secVar : sections) {
                for (const QVariant& itemVar : secVar.toMap().value(u"settings"_s).toList()) {
                    const QVariantMap item = itemVar.toMap();
                    if (item.value(u"id"_s).toString() == u"terminal.tabTitle"_s)
                        settingIndex = item.value(u"setting"_s).toInt();
                }
            }
            QVERIFY(settingIndex >= 0);

            // 1. Set override, then manually type the global value back -> override disappears.
            setTitleField(newTitle);
            QTRY_COMPARE(readStored().value(u"terminal.tabTitle"_s).toString(), newTitle);
            bool isDefault = true;
            QVERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)));
            QVERIFY(!isDefault);
            if (rowName == u"Web"_s)
                QTRY_COMPARE(manager_->model().tab(webTerminalTab)->title, u"Custom Web"_s);

            setTitleField(globalTitle);
            QTRY_VERIFY(!readStored().contains(u"terminal.tabTitle"_s));
            QTRY_VERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)) && isDefault);

            // 2. Set override again, then reset via the real SettingMenu ("Reset to Default").
            setTitleField(newTitle);
            QTRY_COMPARE(readStored().value(u"terminal.tabTitle"_s).toString(), newTitle);
            auto* rowItem = itemNamed(settingsView, u"SettingRow/terminal.tabTitle"_s);
            auto* menu = settingsView->findChild<QObject*>(u"SettingMenu"_s);
            QVERIFY(rowItem && menu);
            QVERIFY(QQuickTest::qWaitForPolish(view));
            const QPoint at = rowItem->mapToScene(QPointF(30, rowItem->height() / 2)).toPoint();
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, at);
            QTRY_VERIFY(menu->property("opened").toBool());
            QQuickItem* resetEntry = nullptr;
            QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, resetEntry), Q_ARG(int, 0)) && resetEntry);
            QVERIFY(resetEntry->isEnabled());
            QTRY_VERIFY(resetEntry->window() && QQuickTest::qWaitForPolish(resetEntry->window()));
            QTest::mouseClick(resetEntry->window(), Qt::LeftButton, Qt::NoModifier,
                              resetEntry->mapToScene(resetEntry->boundingRect().center()).toPoint());
            QTRY_VERIFY(!menu->property("visible").toBool());
            view->requestActivate();
            QTRY_VERIFY(!readStored().contains(u"terminal.tabTitle"_s));
            QTRY_VERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)) && isDefault);
            if (rowName == u"Web"_s)
                QTRY_COMPARE(manager_->model().tab(webTerminalTab)->title, u"Web"_s);
        };

        TabId webSettingsTab;
        editTabTitleAndReset(u"Web"_s, u"Custom ${profile}"_s,
                             [&] { return ssh_->catalog().sessions().sessions().value(sessionId).settings; }, true, &webSettingsTab);
        QVERIFY(!webSettingsTab.isNull());
        // Works on SSH config host even while ssh.config.allowEditing is false.
        editTabTitleAndReset(u"box"_s, u"Box ${profile}"_s,
                             [&] { return ssh_->catalog().hostSettings(u"box"_s); }, true);
        // Works on local terminal profile and omits SSH-only settings.
        editTabTitleAndReset(u"Command Prompt"_s, u"Local ${profile}"_s,
                             [&] { return terminals_->profiles().find(u"cmd"_s)->settings; }, false);

        // Switching session Web's protocol while its settings tab is open updates visible categories.
        QVERIFY(manager_->activateTab(webSettingsTab));
        QQuickItem* webSettingsView = nullptr;
        QTRY_VERIFY((webSettingsView = content(webSettingsTab)) && webSettingsView->window() && webSettingsView->width() > 0);
        QVERIFY(itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
        {
            AppSessionStore& store = ssh_->catalog().sessions();
            const auto before = store.sessions().value(sessionId);
            QVERIFY2(store.update(before, before.name, SerialTarget{.port = u"COM9"_s}, &error), qPrintable(error));
            QTRY_VERIFY(!itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
            const auto asSerial = store.sessions().value(sessionId);
            QVERIFY2(store.update(asSerial, asSerial.name, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error),
                     qPrintable(error));
            QTRY_VERIFY(itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
        }

        // External file modification before saving a setting in the page rejects overwrite and reports status.
        {
            QQuickItem* titleControl = nullptr;
            QTRY_VERIFY((titleControl = itemNamed(webSettingsView, u"SettingControl/terminal.tabTitle"_s)) && titleControl->window());
            QQuickWindow* view = workspace_->window(window_);
            clickItem(titleControl);
            QTRY_VERIFY(titleControl->hasActiveFocus());
            QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
            type(view, u"Conflict ${profile}"_s);
            QFile sessionFile(directory_->filePath(u"user/sessions/items/%1.json"_s.arg(sessionId)));
            const QByteArray externalBytes = R"({"name":"WebExternal","host":"127.0.0.1"})";
            QVERIFY(sessionFile.open(QIODevice::WriteOnly));
            QCOMPARE(sessionFile.write(externalBytes), externalBytes.size());
            sessionFile.close();
            QTest::keyClick(view, Qt::Key_Return);
            QTRY_VERIFY(!itemNamed(view->contentItem(), u"StatusPart/message"_s)->property("text").toString().isEmpty());
            QVERIFY(sessionFile.open(QIODevice::ReadOnly));
            QCOMPARE(sessionFile.readAll(), externalBytes);
        }

        // Editing a hidden local profile from its open terminal tab updates the live tab title.
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(manager_->execute(u"sessions.openLocal"_s));
        const TabId cmdTab = manager_->context().tab;
        QTRY_VERIFY(terminal(cmdTab));
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(manager_->execute(u"sessions.hideLocal"_s));
        QTRY_COMPARE(rowOf(u"Command Prompt"_s), -1);

        QVERIFY(manager_->activateTab(cmdTab));
        QVERIFY(manager_->execute(u"terminal.profileSettings"_s));
        const TabId hiddenSettingsTab = manager_->context().tab;
        QQuickItem* hiddenSettingsView = nullptr;
        QTRY_VERIFY((hiddenSettingsView = content(hiddenSettingsTab)) && hiddenSettingsView->window()
                    && hiddenSettingsView->width() > 0 && hiddenSettingsView->objectName() == u"ContentSettingsPage"_s);
        QQuickItem* hiddenTitle = nullptr;
        QTRY_VERIFY((hiddenTitle = itemNamed(hiddenSettingsView, u"SettingControl/terminal.tabTitle"_s)) && hiddenTitle->window());
        clickItem(hiddenTitle);
        QTRY_VERIFY(hiddenTitle->hasActiveFocus());
        QTest::keyClick(workspace_->window(window_), Qt::Key_A, Qt::ControlModifier);
        type(workspace_->window(window_), u"Hidden ${profile}"_s);
        QTest::keyClick(workspace_->window(window_), Qt::Key_Return);
        QTRY_COMPARE(manager_->model().tab(cmdTab)->title, u"Hidden Command Prompt"_s);
        QVERIFY(manager_->closeTab(cmdTab));
    }

    // Prevents the Local group in SessionsPage from missing profiles, failing to
    // color opened local tabs, or failing to set default and hide profiles.
    void localGroupListsColorsDefaultsAndHidesProfiles()
    {
        terminals_->profiles().setExtraDetected({
            {u"cmd"_s, u"Command Prompt"_s, u"cmd.exe"_s},
            {u"pwsh"_s, u"PowerShell"_s, u"pwsh.exe"_s},
        });
        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Local"_s) >= 0 && rowOf(u"Command Prompt"_s) >= 0 && rowOf(u"PowerShell"_s) >= 0);

        // Tag color applies to the list dot and to an opened local terminal tab.
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(manager_->execute(u"sessions.color"_s, {{u"color"_s, u"purple"_s}}));
        QTRY_VERIFY(itemNamed(content(list_), u"SessionColor-Command Prompt"_s)->isVisible());
        QVERIFY(manager_->execute(u"sessions.openLocal"_s));
        const TabId cmdTab = manager_->context().tab;
        QVERIFY(cmdTab != list_);
        QCOMPARE(manager_->model().tab(cmdTab)->colorId, u"purple"_s);
        QVERIFY(manager_->closeTab(cmdTab));

        // Set PowerShell as default profile.
        QVERIFY(manager_->activateTab(list_));
        page->setCurrent(rowOf(u"PowerShell"_s));
        QVERIFY(manager_->execute(u"sessions.setDefaultLocal"_s));
        QCOMPARE(manager_->settings().value(u"terminal.defaultProfile"_s).toString(), u"pwsh"_s);
        QVERIFY(!manager_->execute(u"sessions.setDefaultLocal"_s));

        // Hiding Command Prompt removes it from the list via overrides.
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(manager_->execute(u"sessions.hideLocal"_s));
        QTRY_COMPARE(rowOf(u"Command Prompt"_s), -1);
        QVERIFY(rowOf(u"PowerShell"_s) >= 0);
    }

    // Prevents SSH host Details from being gated behind ssh.config.allowEditing.
    void opensHostDetailsWhenEditingIsDisabled()
    {
        QVERIFY(!manager_->settings().value(u"ssh.config.allowEditing"_s).toBool());
        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        int boxRow = -1;
        QTRY_VERIFY([&] {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == u"box"_s) {
                    boxRow = i;
                    return true;
                }
            }
            return false;
        }());
        page->setCurrent(boxRow);
        QVERIFY(manager_->execute(u"sessions.hostDetails"_s));
        QQuickWindow* details = nullptr;
        QTRY_VERIFY((details = dialog(u"HostDetailsDialog"_s)));
        QCOMPARE(itemNamed(details->contentItem(), u"alias"_s)->property("text").toString(), u"box"_s);
        QTest::keyClick(details, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"HostDetailsDialog"_s));
    }

    void connectionPickerCommandsAcceptArgumentsWithoutPickers()
    {
        AppSessionStore& store = ssh_->catalog().sessions();
        QString error;
        const QString sessionId = store.add(u"Alpha"_s, SshTarget{.host = u"box"_s}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));

        // ssh.connect rejects unknown/invalid targets and opens known ones without ConnectPicker.
        const auto tabsBefore = manager_->model().tabs().size();
        for (const QVariant& bad : {QVariant(u"session:missing"_s), QVariant(u"host::no-such-host"_s),
                                    QVariant(u"not a valid target!"_s), QVariant(QString()), QVariant(42)}) {
            QVERIFY(!manager_->execute(u"ssh.connect"_s, {{u"target"_s, bad}}));
        }
        QVERIFY(!picker(u"ConnectPicker"_s));
        QCOMPARE(manager_->model().tabs().size(), tabsBefore);

        QVERIFY(manager_->execute(u"ssh.connect"_s, {{u"target"_s, SessionCatalog::reference(sessionId)}}));
        QVERIFY(!picker(u"ConnectPicker"_s));
        const TabId sessionTab = manager_->context().tab;
        QCOMPARE(SshSetup::serverOf(manager_->paneOptions(manager_->model().panes(sessionTab).first())),
                 SessionCatalog::reference(sessionId));

        // ssh.icon applies known icon IDs and restores automatic without IconPicker.
        QVERIFY(!manager_->execute(u"ssh.icon"_s, {{u"icon"_s, u"no-such-icon"_s}}));
        QVERIFY(!manager_->execute(u"ssh.icon"_s, {{u"icon"_s, 123}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(manager_->tabSymbol(sessionTab), u"server"_s);

        QVERIFY(manager_->execute(u"ssh.icon"_s, {{u"icon"_s, u"os/ubuntu"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(manager_->tabSymbol(sessionTab), u"os/ubuntu"_s);

        QVERIFY(manager_->execute(u"ssh.icon"_s, {{u"icon"_s, QString()}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(manager_->tabSymbol(sessionTab), u"server"_s);

        // terminal.chooseEncoding applies known encodings and rejects unknown ones without EncodingPicker.
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(manager_->execute(u"ssh.connect"_s, {{u"target"_s, u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())}}));
        QVERIFY(!picker(u"ConnectPicker"_s));
        const TabId telnetTab = manager_->context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();

        QVERIFY(!manager_->execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, u"NO-SUCH-ENCODING"_s}}));
        QVERIFY(!manager_->execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, 42}}));
        QVERIFY(!picker(u"EncodingPicker"_s));

        QVERIFY(manager_->execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, u"GB18030"_s}}));
        QVERIFY(!picker(u"EncodingPicker"_s));
        line->write("\xc4\xe3\xba\xc3>");
        QTRY_VERIFY(text(telnetTab).contains(u"你好>"_s));

        // terminal.changeBaudRate applies positive integers and rejects invalid values without BaudRatePicker.
        QVERIFY(manager_->execute(u"ssh.connect"_s, {{u"target"_s, u"serial://NOPORT:9600"_s}}));
        const TabId serialTab = manager_->context().tab;
        QTRY_VERIFY(text(serialTab).contains(u"NOPORT"_s));
        for (const QVariant& bad : {QVariant(0), QVariant(-9600), QVariant(115200.5), QVariant(u"9600"_s), QVariant(true)})
            QVERIFY(!manager_->execute(u"terminal.changeBaudRate"_s, {{u"baudRate"_s, bad}}));
        QVERIFY(!picker(u"BaudRatePicker"_s));
        QCOMPARE(SshSetup::serverOf(manager_->paneOptions(manager_->model().panes(serialTab).first())), u"serial://NOPORT:9600"_s);

        QVERIFY(manager_->execute(u"terminal.changeBaudRate"_s, {{u"baudRate"_s, 74880}}));
        QVERIFY(!picker(u"BaudRatePicker"_s));
        QTRY_COMPARE(SshSetup::serverOf(manager_->paneOptions(manager_->model().panes(serialTab).first())), u"serial://NOPORT:74880"_s);
    }

    void sessionPagePickerCommandsAcceptArgumentsWithoutPickers()
    {
        AppSessionStore& store = ssh_->catalog().sessions();
        QString error;
        const QString ownId = store.add(u"Own"_s, SshTarget{.host = u"box"_s}, &error);
        QVERIFY2(!ownId.isEmpty(), qPrintable(error));
        QList<session_tree::Node> tree = store.tree();
        session_tree::append(tree, {}, {.name = u"Work"_s, .children = {{.name = u"Prod"_s}}});
        QVERIFY2(store.setTree(tree, &error), qPrintable(error));

        QVERIFY(manager_->activateTab(list_));
        auto* page = qobject_cast<SessionsPage*>(content(list_)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [page](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        const auto symbolOf = [page, &rowOf](const QString& name) {
            const int r = rowOf(name);
            return r < 0 ? QString() : page->data(page->index(r), Qt::UserRole + 5).toString();
        };
        QTRY_VERIFY(rowOf(u"Own"_s) >= 0 && rowOf(u"Work"_s) >= 0 && rowOf(u"Prod"_s) >= 0);

        // sessions.icon
        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(!manager_->execute(u"sessions.icon"_s, {{u"icon"_s, u"no-such-icon"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QCOMPARE(symbolOf(u"Own"_s), u"server"_s);
        QVERIFY(manager_->execute(u"sessions.icon"_s, {{u"icon"_s, u"os/fedora"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(symbolOf(u"Own"_s), u"os/fedora"_s);
        QVERIFY(manager_->execute(u"sessions.icon"_s, {{u"icon"_s, QString()}}));
        QTRY_COMPARE(symbolOf(u"Own"_s), u"server"_s);

        // sessions.move
        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(!manager_->execute(u"sessions.move"_s, {{u"folder"_s, u"NoSuch/Folder"_s}}));
        QVERIFY(!manager_->execute(u"sessions.move"_s, {{u"folder"_s, 42}}));
        QVERIFY(!picker(u"FolderPicker"_s));
        QCOMPARE(session_tree::find(store.tree(), ownId).size(), 1);

        QVERIFY(manager_->execute(u"sessions.move"_s, {{u"folder"_s, u"Work/Prod"_s}}));
        QVERIFY(!picker(u"FolderPicker"_s));
        const session_tree::Path movedPath = session_tree::find(store.tree(), ownId);
        QCOMPARE(movedPath.size(), 3);
        QCOMPARE(session_tree::names(store.tree(), movedPath.first(2)), QStringList({u"Work"_s, u"Prod"_s}));
        QTRY_COMPARE(page->data(page->index(rowOf(u"Own"_s)), Qt::UserRole + 3).toInt(), 2);

        QVERIFY(manager_->execute(u"sessions.move"_s, {{u"folder"_s, QString()}}));
        QCOMPARE(session_tree::find(store.tree(), ownId).size(), 1);

        page->setCurrent(rowOf(u"Work"_s));
        QVERIFY(!manager_->execute(u"sessions.move"_s, {{u"folder"_s, u"Work"_s}}));
        QVERIFY(!manager_->execute(u"sessions.move"_s, {{u"folder"_s, u"Work/Prod"_s}}));

        // sessions.sort rejects unknown values.
        const QString sortBefore = page->sortOrder();
        QVERIFY(!manager_->execute(u"sessions.sort"_s, {{u"order"_s, u"bogus"_s}}));
        QVERIFY(!manager_->execute(u"sessions.sort"_s, {{u"order"_s, QString()}}));
        QVERIFY(!picker(u"SortPicker"_s));
        QCOMPARE(page->sortOrder(), sortBefore);

        // sessions.restore
        QVERIFY2(store.remove(ownId, &error), qPrintable(error));
        QTRY_COMPARE(rowOf(u"Own"_s), -1);
        QVERIFY(!manager_->execute(u"sessions.restore"_s, {{u"session"_s, u"no-such-id"_s}}));
        QVERIFY(!manager_->execute(u"sessions.restore"_s, {{u"session"_s, QString()}}));
        QVERIFY(!picker(u"DeletedPicker"_s));
        QVERIFY(!store.sessions().contains(ownId));

        QVERIFY(manager_->execute(u"sessions.restore"_s, {{u"session"_s, ownId}}));
        QVERIFY(!picker(u"DeletedPicker"_s));
        QTRY_VERIFY(rowOf(u"Own"_s) >= 0);

        // sessions.import
        QFile file(directory_->filePath(u"arg-import.mxtsessions"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Bookmarks]\nSubRep=\nImgNum=42\n"
                   "db=#109#0%db.example%22%me%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10\n");
        file.close();
        const auto countBefore = store.sessions().size();
        QVERIFY(!manager_->execute(u"sessions.import"_s, {{u"program"_s, u"Unknown"_s}}));
        QVERIFY(!manager_->execute(u"sessions.import"_s, {{u"path"_s, file.fileName()}}));
        QVERIFY(!manager_->execute(u"sessions.import"_s, {{u"program"_s, u"MobaXterm"_s}, {u"path"_s, directory_->filePath(u"missing.mxtsessions"_s)}}));
        QVERIFY(!picker(u"ImportPicker"_s));
        QVERIFY(!dialog(u"ImportDialog"_s));
        QCOMPARE(store.sessions().size(), countBefore);

        QVERIFY(manager_->execute(u"sessions.import"_s, {{u"program"_s, u"MobaXterm"_s}, {u"path"_s, file.fileName()}}));
        QVERIFY(!picker(u"ImportPicker"_s));
        QVERIFY(!dialog(u"ImportDialog"_s));
        QTRY_VERIFY(dialog(u"ImportedDialog"_s));
        QTest::keyClick(dialog(u"ImportedDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"ImportedDialog"_s));
        QCOMPARE(store.sessions().size(), countBefore + 1);
    }

private:
    void configure(const QByteArray& text)
    {
        QFile file(directory_->filePath(u"config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("IdentityAgent none\n" + text); // The user's keys are not for tests.
    }
    void click(TabId tab, const QString& name)
    {
        QQuickItem* target = nullptr;
        QTRY_VERIFY((target = itemNamed(content(tab), name)) && target->isVisible());
        clickItem(target);
    }
    // Types over what a field holds.
    void fill(TabId tab, const QString& name, const QString& text)
    {
        click(tab, name);
        QQuickWindow* window = workspace_->window(window_);
        QTRY_VERIFY(itemNamed(content(tab), name)->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        type(window, text);
        QTest::keyClick(window, Qt::Key_Return);
    }
    // Accepts the next question once it is there.
    void answer(const QString& text)
    {
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SshQuestionDialog"_s)) && question != answered_);
        QTRY_VERIFY(question->activeFocusItem());
        answered_ = question;
        type(question, text);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s) != answered_ || !answered_);
    }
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
    QQuickItem* content(TabId tab) const { return workspace_->content(manager_->model().panes(tab).first()); }
    TerminalPane* terminal(TabId tab) const { return qobject_cast<TerminalPane*>(content(tab)); }
    QString text(TabId tab) const
    {
        if (!terminal(tab))
            return {};
        return terminal(tab)->session().terminal()->access([](Terminal& terminal) {
            terminal.selectAll();
            const QString all = terminal.selectedText();
            terminal.clearSelection();
            return all;
        });
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<SessionRestore> sessions_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    QPointer<QQuickWindow> answered_;
    WindowId window_;
    TabId list_;
};

QTEST_MAIN(SshSetupTest)
#include "ssh_setup_test.moc"
