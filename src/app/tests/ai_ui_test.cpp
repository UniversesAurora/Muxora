#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_setting_tools.hpp"
#include "ai_terminal_tools.hpp"
#include "ai_ui_tools.hpp"
#include "ai_window_tools.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"
#include "session_restore.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions_page.hpp"
#include "ssh_setup.hpp"
#include "startup_requests.hpp"
#include "terminal/terminal_pane.hpp"
#include "test_environment.hpp"
#include "terminal_setup.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"

#include <window_system/dialog_request.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

// Finds the first ref id ("e12") on a line matching kind and optional text.
QString findRef(const QString& tree, const QString& kind, const QString& text = {})
{
    static const QRegularExpression pattern(uR"(^\s*(e\d+)\s+(\S+)(?:\s+(.*))?$)"_s);
    for (const QString& line : tree.split(u'\n', Qt::SkipEmptyParts)) {
        const QRegularExpressionMatch match = pattern.match(line);
        if (!match.hasMatch() || match.captured(2) != kind)
            continue;
        if (text.isEmpty() || line.contains(text))
            return match.captured(1);
    }
    return {};
}

QString findLine(const QString& tree, const QString& id)
{
    const QString prefix = id + u' ';
    for (const QString& line : tree.split(u'\n', Qt::SkipEmptyParts)) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(prefix))
            return trimmed;
    }
    return {};
}

} // namespace

class AiUiTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QFile sshConfig(directory_->filePath(u"ssh/config"_s));
        QVERIFY(QDir().mkpath(directory_->filePath(u"ssh"_s)) && sshConfig.open(QIODevice::WriteOnly));
        sshConfig.write("IdentityAgent none\n");
        sshConfig.close();

        instance_ = std::make_unique<RunningInstance>(directory_->filePath(u"state"_s));
        QCOMPARE(instance_->start({}), RunningInstance::Start::First);
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        TerminalSetup::declareSettings(windows_->settings());
        SshSetup::declareSettings(windows_->settings());
        SessionRestore::declareSettings(windows_->settings());
        StartupRequests::declareSettings(windows_->settings());
        AiAccess::declareSettings(windows_->settings());
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"full"_s));

        terminals_ = new TerminalSetup(*windows_, *workspace_, QList<TerminalProfile>{},
                                       directory_->filePath(u"user"_s));
        restore_ = std::make_unique<SessionRestore>(*windows_, *workspace_);
        connect(terminals_, &TerminalSetup::terminalCreated, restore_.get(), &SessionRestore::follow);
        ssh_ = new SshSetup(*windows_, *workspace_, *terminals_, QuickWorkspace::engine(),
                            directory_->filePath(u"user"_s), directory_->filePath(u"state"_s),
                            directory_->filePath(u"ssh"_s));
        auto placeholder = quickPlaceholderFactory(*windows_, QuickWorkspace::engine());
        workspace_->setContentFactory([this, placeholder](const TabOptions& options, PaneId pane) -> QQuickItem* {
            if (QQuickItem* local = terminals_->create(options, pane))
                return local;
            if (QQuickItem* remote = ssh_->create(options, pane))
                return remote;
            return placeholder(options, pane);
        });

        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addWindowTools(*access_, *windows_, *workspace_);
        addSettingTools(*access_, *windows_);
        addTerminalTools(*access_, *windows_, *workspace_, std::bind_front(&SshSetup::terminalQuestion, ssh_));
        addUiTools(*access_, *windows_, *workspace_);
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(960, 640)});
        tab_ = windows_->addTab(window_, {.title = u"First"_s, .contentType = u"notes"_s});
        QTRY_VERIFY(workspace_->window(window_) && workspace_->window(window_)->isExposed());
    }

    void cleanup()
    {
        access_.reset();
        restore_.reset();
        workspace_.reset();
        ssh_ = nullptr;
        terminals_ = nullptr;
        windows_.reset();
        instance_.reset();
        server_.reset();
        directory_.reset();
    }

    void changesSettingsAndChoosesFromMenus()
    {
        InterfaceAppearanceController look;
        windows_->addTab(window_, {.title = u"Settings"_s, .contentType = u"window_system.settings"_s});
        AiProgram program(directory_->filePath(u"state"_s));

        // Fill a number on the Appearance page.
        QString tree = program.ask(u"ui_read"_s).text();
        const QString appearancePage = findRef(tree, u"listitem"_s, u"\"Appearance\""_s);
        QVERIFY2(!appearancePage.isEmpty(), qPrintable(tree));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, appearancePage}}).second);

        tree = program.ask(u"ui_read"_s).text();
        const QString fontSizeBox = findRef(tree, u"spinbox"_s, u"\"Interface font size\""_s);
        QVERIFY2(!fontSizeBox.isEmpty(), qPrintable(tree));
        const auto filled = program.ask(u"ui_act"_s, {{u"id"_s, fontSizeBox}, {u"action"_s, u"fill"_s}, {u"text"_s, u"16"_s}});
        QVERIFY2(filled.ok, qPrintable(filled.texts.join(u'\n')));
        QCOMPARE(look.appearance().fontSize, 16);
        QVERIFY2(filled.facts()["control"_L1].toString().contains("16 px"_L1),
                 qPrintable(filled.facts()["control"_L1].toString()));

        // Toggle a switch on the Tabs page, and check unsupported-action reporting.
        const QString tabsPage = findRef(tree, u"listitem"_s, u"\"Tabs\""_s);
        QVERIFY2(!tabsPage.isEmpty(), qPrintable(tree));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, tabsPage}}).second);

        const QString multilineSwitch = findRef(program.ask(u"ui_read"_s, {{u"query"_s, u"Show tabs in multiple rows"_s}}).text(),
                                                u"switch"_s, u"\"Show tabs in multiple rows\""_s);
        QVERIFY(!multilineSwitch.isEmpty());
        const auto wrong = program.call(u"ui_act"_s, {{u"id"_s, multilineSwitch}, {u"action"_s, u"fill"_s}, {u"text"_s, u"on"_s}});
        QVERIFY(!wrong.second && wrong.first.contains("toggle"_L1));

        const bool multilineBefore = windows_->tabAppearance().multiline;
        const auto toggled = program.ask(u"ui_act"_s, {{u"id"_s, multilineSwitch}, {u"action"_s, u"toggle"_s}});
        QVERIFY2(toggled.ok, qPrintable(toggled.texts.join(u'\n')));
        QCOMPARE(windows_->tabAppearance().multiline, !multilineBefore);

        // Open a ComboBox popup by pressing it, then press an item in the popup.
        tree = program.ask(u"ui_read"_s).text();
        const QString newTabCombo = findRef(tree, u"combobox"_s, u"\"New tab position\""_s);
        QVERIFY2(!newTabCombo.isEmpty(), qPrintable(tree));
        const auto comboOpened = program.ask(u"ui_act"_s, {{u"id"_s, newTabCombo}});
        QVERIFY2(comboOpened.ok && !comboOpened.facts()["opened"_L1].toArray().isEmpty(),
                 qPrintable(comboOpened.texts.join(u'\n')));
        tree = program.ask(u"ui_read"_s).text();
        const QString endOption = findRef(tree, u"listitem"_s, u"\"End of tab group\""_s);
        QVERIFY2(!endOption.isEmpty(), qPrintable(tree));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, endOption}}).second);
        QCOMPARE(windows_->behavior().newTabPosition, NewTabPosition::End);

        // Open the View menu and press an item.
        const QString viewMenu = findRef(program.ask(u"ui_read"_s).text(), u"menuitem"_s, u"\"View\""_s);
        QVERIFY(!viewMenu.isEmpty());
        const bool statusBefore = windows_->windowViewState(window_).effective.statusBar;
        const auto menuOpened = program.ask(u"ui_act"_s, {{u"id"_s, viewMenu}});
        QVERIFY2(menuOpened.ok && !menuOpened.facts()["opened"_L1].toArray().isEmpty(),
                 qPrintable(menuOpened.texts.join(u'\n')));
        const QString statusItem = findRef(program.ask(u"ui_read"_s).text(), u"menuitem"_s, u"Show status bar"_s);
        QVERIFY(!statusItem.isEmpty());
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, statusItem}}).second);
        QCOMPARE(windows_->windowViewState(window_).effective.statusBar, !statusBefore);

        // AI settings row is also readable on the AI settings page.
        const QString aiPage = findRef(program.ask(u"ui_read"_s).text(), u"listitem"_s, u"\"AI\""_s);
        QVERIFY(!aiPage.isEmpty());
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, aiPage}}).second);
        const QString aiCombo = findRef(program.ask(u"ui_read"_s).text(), u"combobox"_s, u"\"AI programs may\""_s);
        QVERIFY(!aiCombo.isEmpty());
    }

    void fillsDialogHidesExistingPasswordAndExplainsGoneControl()
    {
        QString acceptedName;
        QString acceptedToken;
        DialogRequest dialog;
        dialog.name = u"FolderDialog"_s;
        dialog.title = u"New folder"_s;
        dialog.fields = {{u"name"_s, u"Folder name"_s, DialogField::Kind::Text, u"Draft"_s},
                         {u"token"_s, u"Token"_s, DialogField::Kind::Password, u"top-secret-value"_s}};
        dialog.accepted = [&](const QVariantMap& values) {
            acceptedName = values.value(u"name"_s).toString();
            acceptedToken = values.value(u"token"_s).toString();
        };
        QVERIFY(windows_->openDialog(window_, std::move(dialog)) != 0);

        AiProgram program(directory_->filePath(u"state"_s));
        QString tree;
        QVERIFY(QTest::qWaitFor([&] {
            tree = program.ask(u"ui_read"_s).text();
            return !findRef(tree, u"button"_s, u"\"OK\""_s).isEmpty();
        }));
        QVERIFY2(!tree.contains("top-secret-value"_L1), qPrintable(tree));

        const QString nameBox = findRef(tree, u"editabletext"_s, u"\"Folder name\""_s);
        const QString tokenBox = findRef(tree, u"editabletext"_s, u"\"Token\""_s);
        const QString okButton = findRef(tree, u"button"_s, u"\"OK\""_s);
        QVERIFY2(!nameBox.isEmpty() && !tokenBox.isEmpty() && !okButton.isEmpty(), qPrintable(tree));
        QVERIFY2(findLine(tree, tokenBox).contains("= (hidden)"_L1), qPrintable(findLine(tree, tokenBox)));

        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, nameBox}, {u"action"_s, u"fill"_s}, {u"text"_s, u"Projects"_s}}).second);
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, tokenBox}, {u"action"_s, u"fill"_s}, {u"text"_s, u"rotated-token"_s}}).second);
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, okButton}}).second);
        QCOMPARE(acceptedName, u"Projects"_s);
        QCOMPARE(acceptedToken, u"rotated-token"_s);

        // Once the dialog has closed, acting on its controls explains they are gone.
        const auto [goneError, goneOk] = program.call(u"ui_act"_s, {{u"id"_s, nameBox}, {u"action"_s, u"fill"_s}, {u"text"_s, u"Other"_s}});
        QVERIFY(!goneOk);
        QVERIFY2(goneError.contains(nameBox) && goneError.contains("ui_read"_L1), qPrintable(goneError));

        // Notes tab reports document role without exposing editor body text.
        const QString notesTree = program.ask(u"ui_read"_s).text();
        QVERIFY2(notesTree.contains("document \"Notes\""_L1) && !notesTree.contains("ssh-keygen"_L1), qPrintable(notesTree));
    }

    // What just opened unfolds, and has nothing to read yet at its beginning.
    void readsADialogThatHasJustOpened()
    {
        const SystemAnimations animations;
        AiProgram program(directory_->filePath(u"state"_s));
        QVERIFY(program.ask(u"ui_read"_s).ok);

        DialogRequest request;
        request.title = u"Just opened"_s;
        request.acceptText = u"Fine"_s;
        QVERIFY(windows_->openDialog(window_, std::move(request)));
        const QString tree = program.ask(u"ui_read"_s).text();
        QVERIFY2(!findRef(tree, u"button"_s, u"\"Fine\""_s).isEmpty(), qPrintable(tree));
    }

    void scrollsAListDownAndPressesAnItem()
    {
        QList<AppSessionStore::Session> items;
        QList<session_tree::Node> nodes;
        for (int i = 1; i <= 25; ++i) {
            const QString id = u"s%1"_s.arg(i);
            const QString name = u"Server %1"_s.arg(i, 2, 10, u'0');
            items.append({.id = id, .name = name, .target = SshTarget{.host = u"127.0.0.1"_s}});
            nodes.append({.id = id});
        }
        QString error;
        QVERIFY2(ssh_->catalog().sessions().insert(items, &error) && ssh_->catalog().sessions().setTree(nodes, &error),
                 qPrintable(error));

        workspace_->window(window_)->resize(960, 260);
        const TabId tab = windows_->addTab(window_, {.title = u"Sessions"_s, .contentType = u"sessions"_s});
        QTRY_VERIFY(workspace_->content(windows_->model().panes(tab).first()) != nullptr);

        AiProgram program(directory_->filePath(u"state"_s));
        QString tree;
        QString listRef;
        QVERIFY(QTest::qWaitFor([&] {
            tree = program.ask(u"ui_read"_s).text();
            listRef = findRef(tree, u"list"_s, u"scrollDown"_s);
            return !listRef.isEmpty();
        }));
        QVERIFY2(findRef(tree, u"listitem"_s, u"Server 25"_s).isEmpty(), qPrintable(tree));

        for (int step = 0; step < 8 && findRef(tree, u"listitem"_s, u"Server 25"_s).isEmpty(); ++step) {
            QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, listRef}, {u"action"_s, u"scrollDown"_s}}).second);
            tree = program.ask(u"ui_read"_s).text();
        }
        const QString targetRow = findRef(tree, u"listitem"_s, u"Server 25"_s);
        QVERIFY2(!targetRow.isEmpty(), qPrintable(tree));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, targetRow}}).second);
        QTRY_COMPARE(windows_->model().tab(windows_->context().tab)->title, u"Server 25"_s);
    }

    void logsInThroughSshHostKeyAndPasswordDialogs()
    {
        server_ = std::make_unique<SshTestServer>(
            directory_->filePath(u"host_key"_s),
            SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run});
        QFile sshConfig(directory_->filePath(u"ssh/config"_s));
        QVERIFY(sshConfig.open(QIODevice::WriteOnly));
        sshConfig.write("IdentityAgent none\nHost box\n  HostName 127.0.0.1\n  User me\n  Port "
                        + QByteArray::number(server_->port()) + "\n");
        sshConfig.close();

        const TabId sessionsTab = windows_->addTab(window_, {.title = u"Sessions"_s, .contentType = u"sessions"_s});
        QTRY_VERIFY(workspace_->content(windows_->model().panes(sessionsTab).first()) != nullptr);

        AiProgram program(directory_->filePath(u"state"_s));
        QString tree;
        QString boxRow;
        QVERIFY(QTest::qWaitFor([&] {
            tree = program.ask(u"ui_read"_s).text();
            boxRow = findRef(tree, u"listitem"_s, u"\"box"_s);
            return !boxRow.isEmpty();
        }));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, boxRow}}).second);

        // 1. Host-key confirmation dialog opens: AI reads and presses "Trust and connect".
        QString trustButton;
        QVERIFY(QTest::qWaitFor([&] {
            tree = program.ask(u"ui_read"_s).text();
            trustButton = findRef(tree, u"button"_s, u"\"Trust and connect\""_s);
            return !trustButton.isEmpty();
        }));
        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, trustButton}}).second);

        // 2. Password dialog opens: empty password field has no "(hidden)" yet; AI fills "secret" and presses "Log in".
        QString passwordField;
        QString loginButton;
        QVERIFY(QTest::qWaitFor([&] {
            tree = program.ask(u"ui_read"_s).text();
            passwordField = findRef(tree, u"editabletext"_s, u"\"Password\""_s);
            loginButton = findRef(tree, u"button"_s, u"\"Log in\""_s);
            return !passwordField.isEmpty() && !loginButton.isEmpty();
        }));
        QVERIFY2(!findLine(tree, passwordField).contains("(hidden)"_L1), qPrintable(findLine(tree, passwordField)));

        const auto filledPw = program.ask(u"ui_act"_s, {{u"id"_s, passwordField}, {u"action"_s, u"fill"_s}, {u"text"_s, u"secret"_s}});
        QVERIFY2(filledPw.ok, qPrintable(filledPw.texts.join(u'\n')));
        const QString updatedPwLine = filledPw.facts()["control"_L1].toString();
        QVERIFY2(updatedPwLine.contains("= (hidden)"_L1) && !updatedPwLine.contains("secret"_L1), qPrintable(updatedPwLine));

        QVERIFY(program.call(u"ui_act"_s, {{u"id"_s, loginButton}}).second);

        // 3. SSH terminal connects and opens shell on SshTestServer.
        QVERIFY(QTest::qWaitFor([&] {
            const TabId active = windows_->context().tab;
            if (active == sessionsTab || windows_->model().tab(active)->title != "box"_L1)
                return false;
            return program.ask(u"terminal_read"_s).text().contains("size "_L1);
        }));
        const QString connectedTree = program.ask(u"ui_read"_s).text();
        QVERIFY2(connectedTree.contains("terminal \"box\""_L1) && connectedTree.contains("use terminal_read"_L1)
                     && !connectedTree.contains("size "_L1),
                 qPrintable(connectedTree));
    }

    // After a wrong password the server takes its time, and then the login asks
    // again. Waiting for the terminal has to tell, and nothing typed there may
    // seem to have arrived.
    void waitingTellsThatTheLoginAsksAgain()
    {
        server_ = std::make_unique<SshTestServer>(
            directory_->filePath(u"host_key"_s),
            SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run});
        QVERIFY(windows_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        const TabId tab = windows_->addTab(window_, {.title = u"server"_s, .contentType = u"terminal.ssh"_s,
                                                     .state = {{u"target"_s, u"me@127.0.0.1:%1"_s.arg(server_->port())}}});
        const QJsonObject target{{u"target"_s, windows_->model().panes(tab).first().toString(QUuid::WithoutBraces)}};
        const auto with = [&](QJsonObject arguments) {
            arguments.insert(u"target"_s, target[u"target"_s]);
            return arguments;
        };

        AiProgram program(directory_->filePath(u"state"_s));
        const auto logIn = [&](const QString& password) {
            const auto asked = program.ask(u"terminal_wait"_s, target);
            QCOMPARE(asked.facts()["result"_L1].toString(), u"waiting for the login"_s);
            QCOMPARE(asked.facts()["status"_L1].toString(), u"connecting"_s);
            QVERIFY(asked.facts()["asks_user"_L1].toString().contains("password"_L1, Qt::CaseInsensitive));
            const auto typed = program.ask(u"terminal_input"_s, with({{u"text"_s, password}}));
            QVERIFY(!typed.ok);

            QString field;
            QString button;
            QVERIFY(QTest::qWaitFor([&] {
                const QString tree = program.ask(u"ui_read"_s).text();
                field = findRef(tree, u"editabletext"_s, u"\"Password\""_s);
                button = findRef(tree, u"button"_s, u"\"Log in\""_s);
                return !field.isEmpty() && !button.isEmpty();
            }));
            QVERIFY(program.ask(u"ui_act"_s, {{u"id"_s, field}, {u"action"_s, u"fill"_s}, {u"text"_s, password}}).ok);
            QVERIFY(program.ask(u"ui_act"_s, {{u"id"_s, button}}).ok);
        };
        logIn(u"wrong"_s);
        if (QTest::currentTestFailed())
            return;
        logIn(u"secret"_s);
        if (QTest::currentTestFailed())
            return;

        const auto typed = program.ask(u"terminal_input"_s, with({{u"steps"_s, QJsonArray{
            QJsonObject{{u"text"_s, u"hello"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}},
            QJsonObject{{u"wait"_s, u"\\[hello\\]"_s}},
        }}}));
        QVERIFY2(typed.ok, qPrintable(typed.texts.join(u'\n')));
        QCOMPARE(typed.facts()["status"_L1].toString(), u"connected"_s);
        QCOMPARE(typed.facts()["done"_L1].toInt(), 2);
    }

    void cannotOperateMuxoraPermissionPrompt()
    {
        windows_->addTab(window_, {.title = u"Second"_s, .contentType = u"notes"_s});
        AiProgram program(directory_->filePath(u"state"_s));
        const QString firstTabRef = findRef(program.ask(u"ui_read"_s).text(), u"tab"_s, u"\"First\""_s);
        QVERIFY(!firstTabRef.isEmpty());

        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"limited"_s));
        const int pending = program.start(u"ui_act"_s, {{u"id"_s, firstTabRef}});
        QQuickWindow* approval = nullptr;
        QTRY_VERIFY((approval = dialogNamed(u"AiRequest"_s)) != nullptr);

        // Details shows the target control's role and name so the user knows what "e..." refers to.
        QQuickItem* details = itemNamed(approval->contentItem(), u"arguments"_s);
        QVERIFY(details);
        QVERIFY2(details->property("text").toString().contains("tab \"First\""_L1),
                 qPrintable(details->property("text").toString()));

        // ui_read lists AiRequest normally, but ui_act refuses to operate its controls.
        AiProgram secondClient(directory_->filePath(u"state"_s));
        const QString duringAsk = secondClient.ask(u"ui_read"_s).text();
        const QString allowButton = findRef(duringAsk, u"button"_s, u"\"Allow once\""_s);
        QVERIFY2(!allowButton.isEmpty(), qPrintable(duringAsk));
        const auto [selfApproveErr, selfApproveOk] = secondClient.call(u"ui_act"_s, {{u"id"_s, allowButton}});
        QVERIFY(!selfApproveOk);
        QVERIFY2(selfApproveErr.contains("Only the user"_L1), qPrintable(selfApproveErr));

        // Even after the user has always allowed it to control Muxora, it
        // cannot click "Allow once" on the question about something else.
        clickItem(itemNamed(approval->contentItem(), u"DialogDiscard"_s));
        QVERIFY(program.reply(pending).ok);
        QTRY_VERIFY(dialogNamed(u"AiRequest"_s) == nullptr);

        const int pendingCmd = program.start(u"setting_write"_s, {{u"values"_s, QJsonObject{{u"ai.readFiles"_s, u"never"_s}}}});
        QTRY_VERIFY((approval = dialogNamed(u"AiRequest"_s)) != nullptr);
        const QString allowCmdButton = findRef(program.ask(u"ui_read"_s).text(), u"button"_s, u"\"Allow once\""_s);
        QVERIFY(!allowCmdButton.isEmpty());
        QVERIFY(!program.call(u"ui_act"_s, {{u"id"_s, allowCmdButton}}).second);
        clickItem(itemNamed(approval->contentItem(), u"DialogAccept"_s));
        QVERIFY(program.reply(pendingCmd).ok);
    }

private:
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    std::unique_ptr<SessionRestore> restore_;
    SshSetup* ssh_ = nullptr;
    std::unique_ptr<AiAccess> access_;
    WindowId window_;
    TabId tab_;
};

QTEST_MAIN(AiUiTest)
#include "ai_ui_test.moc"
