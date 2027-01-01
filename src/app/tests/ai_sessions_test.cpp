// SPDX-License-Identifier: MIT
#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_session_tools.hpp"
#include "ai_terminal_tools.hpp"
#include "ai_window_tools.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"
#include "sessions_page.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"
#include "keys/ssh_key.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class AiSessionsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(QDir(directory_->path()).mkpath(u"ssh"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"user"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"state"_s));

        key_ = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        keyFile_ = directory_->filePath(u"ssh/id_ed25519"_s);
        QString keyError;
        QVERIFY2(key_.save(keyFile_, &keyError), qPrintable(keyError));

        writeConfig("# keep comment\nHost box\n  HostName 127.0.0.1\n  User me\n  Port 2201\n  IdentityFile \""
                    + keyFile_.toUtf8() + "\"\n");

        instance_ = std::make_unique<RunningInstance>(directory_->filePath(u"state"_s));
        QCOMPARE(instance_->start({}), RunningInstance::Start::First);

        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        TerminalSetup::declareSettings(windows_->settings());
        SshSetup::declareSettings(windows_->settings());
        AiAccess::declareSettings(windows_->settings());

        TerminalProfile cmd{u"cmd"_s, u"Command Prompt"_s,
                            u"\"%1\\System32\\cmd.exe\" /d"_s.arg(qEnvironmentVariable("SystemRoot"))};
        cmd.environment.insert(u"SECRET_TOKEN"_s, u"super-secret-env-token"_s);
        terminals_ = new TerminalSetup(*windows_, *workspace_, {cmd}, directory_->filePath(u"user"_s));
        ssh_ = new SshSetup(*windows_, *workspace_, *terminals_, QuickWorkspace::engine(),
                            directory_->filePath(u"user"_s), directory_->filePath(u"state"_s),
                            directory_->filePath(u"ssh"_s));
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) {
            if (QQuickItem* local = terminals_->create(tab, pane))
                return local;
            return ssh_->create(tab, pane);
        });

        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addWindowTools(*access_, *windows_, *workspace_);
        addTerminalTools(*access_, *windows_, *workspace_);
        addSessionTools(*access_, *windows_, *workspace_, *terminals_, *ssh_);
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"full"_s));

        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        sessionsTab_ = windows_->addTab(window_, {u"Sessions"_s, u"sessions"_s, {}});
        program_ = std::make_unique<AiProgram>(directory_->filePath(u"state"_s));
        QTRY_VERIFY(sessionsPage() != nullptr);
    }

    void cleanup()
    {
        program_.reset();
        access_.reset();
        workspace_.reset();
        windows_.reset();
        instance_.reset();
        directory_.reset();
    }

    void listsSearchesAndCapsCatalog()
    {
        const QString savedRef = createSaved({
            {u"name"_s, u"Prod Web"_s},
            {u"folder"_s, u"Prod/Cluster"_s},
            {u"host"_s, u"127.0.0.1"_s},
            {u"user"_s, u"deploy"_s},
            {u"port"_s, 2222},
            {u"favorite"_s, true},
        });

        const QJsonArray all = program_->read(u"session_list"_s)["sessions"_L1].toArray();
        QCOMPARE(all.size(), 3);
        QCOMPARE(all[0]["reference"_L1].toString(), savedRef);
        QCOMPARE(all[0]["folder"_L1].toString(), u"Prod/Cluster"_s);
        QCOMPARE(all[0]["address"_L1].toString(), u"deploy@127.0.0.1:2222"_s);
        QCOMPARE(all[0]["favorite"_L1].toBool(), true);
        QCOMPARE(all[1]["reference"_L1].toString(), u"host::box"_s);
        QCOMPARE(all[1]["address"_L1].toString(), u"me@127.0.0.1:2201"_s);
        QCOMPARE(all[2]["reference"_L1].toString(), u"cmd"_s);
        QCOMPARE(all[2]["default"_L1].toBool(), true);

        const QJsonObject matched = program_->read(u"session_list"_s, {{u"query"_s, u"cluster DEPLOY"_s}});
        QCOMPARE(matched["sessions"_L1].toArray().size(), 1);
        QCOMPARE(matched["sessions"_L1].toArray()[0]["reference"_L1].toString(), savedRef);
        QVERIFY(!matched.contains("note"_L1));

        QList<AppSessionStore::Session> batch;
        for (int i = 1; i <= 105; ++i)
            batch.append({.id = QUuid::createUuid().toString(QUuid::WithoutBraces), .name = u"Bulk %1"_s.arg(i), .target = SshTarget{.host = u"127.0.0.1"_s}});
        QString error;
        QVERIFY2(ssh_->catalog().sessions().insert(batch, &error), qPrintable(error));

        const QJsonObject capped = program_->read(u"session_list"_s);
        QCOMPARE(capped["sessions"_L1].toArray().size(), 100);
        QVERIFY2(capped["more"_L1].toString().contains(u"8"_s), qPrintable(capped["more"_L1].toString()));
    }

    void readsItemSettingsWithoutSecretsOrLocalEnvironment()
    {
        const QString savedRef = createSaved({
            {u"name"_s, u"Prod Web"_s},
            {u"folder"_s, u"Prod"_s},
            {u"host"_s, u"127.0.0.1"_s},
            {u"options"_s, QJsonArray{u"IdentityFile \"%1\""_s.arg(keyFile_), u"Compression yes"_s}},
            {u"settings"_s, QJsonObject{{u"terminal.fontSize"_s, 15}}},
        });

        for (const QString& ref : {savedRef, u"host::box"_s, u"cmd"_s}) {
            const auto [raw, ok] = program_->call(u"session_list"_s, {{u"reference"_s, ref}});
            QVERIFY2(ok, qPrintable(raw));
            QVERIFY(!raw.contains(u"PRIVATE KEY"_s));
            QVERIFY(!raw.contains(QString::fromLatin1(key_.privateKey.left(24))));
            QVERIFY(!raw.contains(u"super-secret-env-token"_s));
            QVERIFY(!raw.contains(u"environment"_s));
        }

        const QJsonObject detail = program_->read(u"session_list"_s, {{u"reference"_s, savedRef}});
        QCOMPARE(detail["settings"_L1].toObject()["terminal.fontSize"_L1].toInt(), 15);
        QVERIFY(detail["options"_L1].toArray().contains(u"Compression yes"_s));
    }

    void readOnlyAccessAllowsListingAndBlocksChanges()
    {
        const QString savedRef = createSaved({{u"name"_s, u"Box"_s}, {u"host"_s, u"127.0.0.1"_s}});
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"read"_s));

        QVERIFY(program_->call(u"session_list"_s).second);
        QVERIFY(!program_->call(u"session_save"_s, {{u"session"_s, QJsonObject{{u"name"_s, u"No"_s}, {u"host"_s, u"127.0.0.1"_s}}}}).second);
        QVERIFY(!program_->call(u"session_delete"_s, {{u"reference"_s, savedRef}}).second);
        QVERIFY(!program_->call(u"session_open"_s, {{u"reference"_s, u"cmd"_s}}).second);
    }

    void createsSessionVisibleInUiAndOpensIt()
    {
        QVERIFY(windows_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        SshTestServer server(directory_->filePath(u"host_key"_s),
                             SshTestServer::Accepts{.publicKey = key_.publicKey.text.section(u' ', 1).toLatin1(),
                                                    .commands = SshTestServer::Commands::Run});

        const QString reference = createSaved({
            {u"name"_s, u"App Server"_s},
            {u"folder"_s, u"Staging"_s},
            {u"host"_s, u"127.0.0.1"_s},
            {u"user"_s, u"ops"_s},
            {u"port"_s, server.port()},
            {u"options"_s, QJsonArray{u"IdentityFile \"%1\""_s.arg(keyFile_), u"StrictHostKeyChecking no"_s}},
        });

        SessionsPage* page = sessionsPage();
        QStringList shownNames;
        for (int row = 0; row < page->rowCount(); ++row)
            shownNames << page->data(page->index(row, 0), Qt::UserRole + 1).toString();
        QVERIFY(shownNames.contains(u"Staging"_s) && shownNames.contains(u"App Server"_s));

        const QJsonObject opened = program_->read(u"session_open"_s, {{u"reference"_s, reference}});
        QCOMPARE(opened["status"_L1].toString(), u"connected"_s);
        const QString paneShort = opened["pane"_L1].toString();
        QCOMPARE(server.logins(), 1);

        const auto typed = program_->ask(u"terminal_input"_s, {
            {u"target"_s, paneShort},
            {u"text"_s, u"hello"_s},
            {u"keys"_s, QJsonArray{u"Enter"_s}},
        });
        QVERIFY2(typed.ok, qPrintable(typed.texts.join(u'\n')));
        QTRY_VERIFY(paneText(paneShort).contains(u"[hello]"_s));
    }

    void updatesOnlyGivenFieldsAndResetsWithNull()
    {
        const QString reference = createSaved({
            {u"name"_s, u"Database"_s},
            {u"folder"_s, u"Core"_s},
            {u"host"_s, u"127.0.0.1"_s},
            {u"user"_s, u"dbadmin"_s},
            {u"port"_s, 2200},
            {u"jumps"_s, QJsonArray{u"jump@127.0.0.1:2201"_s}},
            {u"favorite"_s, true},
            {u"options"_s, QJsonArray{u"Compression yes"_s}},
            {u"settings"_s, QJsonObject{{u"terminal.scrollbackLines"_s, 5000}}},
        });

        QJsonObject roundTrip = program_->read(u"session_list"_s, {{u"reference"_s, reference}});
        roundTrip.insert(u"port"_s, 2299);
        roundTrip.insert(u"jumps"_s, QJsonValue::Null);
        QVERIFY(program_->call(u"session_save"_s, {{u"reference"_s, reference}, {u"session"_s, roundTrip}}).second);

        const QJsonObject after = program_->read(u"session_list"_s, {{u"reference"_s, reference}});
        QCOMPARE(after["name"_L1].toString(), u"Database"_s);
        QCOMPARE(after["folder"_L1].toString(), u"Core"_s);
        QCOMPARE(after["user"_L1].toString(), u"dbadmin"_s);
        QCOMPARE(after["port"_L1].toInt(), 2299);
        QVERIFY(!after.contains("jumps"_L1));
        QCOMPARE(after["favorite"_L1].toBool(), true);
        QCOMPARE(after["options"_L1].toArray(), QJsonArray{u"Compression yes"_s});
        QCOMPARE(after["settings"_L1].toObject()["terminal.scrollbackLines"_L1].toInt(), 5000);
    }

    void refusesInvalidValuesAndPasswords_data()
    {
        QTest::addColumn<QJsonObject>("session");
        QTest::addColumn<bool>("isPassword");

        QTest::newRow("empty name") << QJsonObject{{u"name"_s, u" "_s}, {u"host"_s, u"127.0.0.1"_s}} << false;
        QTest::newRow("bad host") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"bad host"_s}} << false;
        QTest::newRow("raw without port") << QJsonObject{{u"name"_s, u"x"_s}, {u"kind"_s, u"raw"_s}, {u"host"_s, u"127.0.0.1"_s}} << false;
        QTest::newRow("wrong kind field") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"baudRate"_s, 9600}} << false;
        QTest::newRow("unknown ssh option") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"options"_s, QJsonArray{u"NoSuchDirective 1"_s}}} << false;
        QTest::newRow("password field") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"password"_s, u"secret"_s}} << true;
        QTest::newRow("passphrase field") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"passphrase"_s, u"secret"_s}} << true;
        QTest::newRow("password in user") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"user"_s, u"me:secret"_s}} << true;
        QTest::newRow("password in host") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"me:secret@127.0.0.1"_s}} << true;
        QTest::newRow("password in proxy") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"proxy"_s, u"socks5://me:secret@127.0.0.1:1080"_s}} << true;
        QTest::newRow("password in options") << QJsonObject{{u"name"_s, u"x"_s}, {u"host"_s, u"127.0.0.1"_s}, {u"options"_s, QJsonArray{u"Password secret"_s}}} << true;
    }

    void refusesInvalidValuesAndPasswords()
    {
        QFETCH(QJsonObject, session);
        QFETCH(bool, isPassword);

        const auto [text, ok] = program_->call(u"session_save"_s, {{u"session"_s, session}});
        QVERIFY(!ok);
        if (isPassword)
            QVERIFY2(text.contains(u"window"_s, Qt::CaseInsensitive) && text.contains(u"user"_s, Qt::CaseInsensitive), qPrintable(text));
        QVERIFY(ssh_->catalog().sessions().sessions().isEmpty());
    }

    void deletesRestoresAndRefusesDeletingLocalProfile()
    {
        const QString reference = createSaved({{u"name"_s, u"Temp Box"_s}, {u"host"_s, u"127.0.0.1"_s}});
        const QString sessionId = SessionCatalog::sessionId(reference);

        const QJsonObject deleted = program_->read(u"session_delete"_s, {{u"reference"_s, reference}});
        QCOMPARE(deleted["deleted"_L1].toString(), reference);
        QCOMPARE(deleted["restorable"_L1].toBool(), true);
        QVERIFY(ssh_->catalog().sessions().sessions().isEmpty());

        const PaneId sessionsPane = windows_->model().panes(sessionsTab_).first();
        QVERIFY(program_->call(u"command_run"_s, {
            {u"command"_s, u"sessions.restore"_s},
            {u"target"_s, sessionsPane.toString(QUuid::WithoutBraces).first(8)},
            {u"arguments"_s, QJsonObject{{u"session"_s, sessionId}}},
        }).second);
        QCOMPARE(ssh_->catalog().sessions().sessions().size(), 1);

        QVERIFY(!program_->call(u"session_delete"_s, {{u"reference"_s, u"cmd"_s}}).second);
    }

    void opensLocalProfileBesidePaneInDirectory()
    {
        const QString startDir = directory_->filePath(u"work-dir"_s);
        QVERIFY(QDir().mkpath(startDir));
        const QString firstShort = windows_->model().panes(sessionsTab_).first().toString(QUuid::WithoutBraces).first(8);

        const QJsonObject opened = program_->read(u"session_open"_s, {
            {u"reference"_s, u"cmd"_s},
            {u"place"_s, u"right"_s},
            {u"target"_s, firstShort},
            {u"directory"_s, startDir},
        });
        QCOMPARE(opened["status"_L1].toString(), u"connected"_s);
        const QString newPaneShort = opened["pane"_L1].toString();
        QCOMPARE(windows_->model().panes(sessionsTab_).size(), 2);

        QTRY_VERIFY(paneText(newPaneShort).contains(u'>'));
        QVERIFY(program_->ask(u"terminal_input"_s, {
            {u"target"_s, newPaneShort},
            {u"text"_s, u"cd"_s},
            {u"keys"_s, QJsonArray{u"Enter"_s}},
        }).ok);
        QTRY_VERIFY2(paneText(newPaneShort).contains(QDir::toNativeSeparators(startDir), Qt::CaseInsensitive),
                     qPrintable(paneText(newPaneShort)));
    }

    void reportsTerminalErrorWhenPortIsClosed()
    {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 closedPort = probe.serverPort();
        probe.close();

        const QJsonObject opened = program_->read(u"session_open"_s, {
            {u"reference"_s, u"me@127.0.0.1:%1"_s.arg(closedPort)},
        });
        QCOMPARE(opened["status"_L1].toString(), u"disconnected"_s);
        const QString reportedError = opened["error"_L1].toString();
        QVERIFY(!reportedError.isEmpty());
        QTRY_VERIFY2(paneText(opened["pane"_L1].toString()).contains(reportedError), qPrintable(reportedError));
    }

    void returnsWaitingForLoginWhenPasswordIsRequired()
    {
        QVERIFY(windows_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        SshTestServer server(directory_->filePath(u"pw_host_key"_s),
                             SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run});

        const AiProgram::Reply reply = program_->ask(u"session_open"_s, {
            {u"reference"_s, u"me@127.0.0.1:%1"_s.arg(server.port())},
        });
        QVERIFY2(reply.ok, qPrintable(reply.texts.join(u'\n')));
        QCOMPARE(reply.texts.size(), 1);
        QCOMPARE(reply.facts()["status"_L1].toString(), u"waiting_for_login"_s);
        QCOMPARE(server.logins(), 0);
        QTRY_VERIFY(openDialog(u"SshQuestionDialog"_s) != nullptr);
    }

    void respectsAllowEditingAndConfirmationForOpenSshHosts()
    {
        const QByteArray original = readConfig();

        QVERIFY(!program_->call(u"session_save"_s, {{u"reference"_s, u"host::box"_s}, {u"session"_s, QJsonObject{{u"port"_s, 2299}}}}).second);
        QVERIFY(!program_->call(u"session_save"_s, {{u"session"_s, QJsonObject{{u"kind"_s, u"ssh_config"_s}, {u"name"_s, u"added"_s}, {u"host"_s, u"127.0.0.1"_s}}}}).second);
        QVERIFY(!program_->call(u"session_delete"_s, {{u"reference"_s, u"host::box"_s}}).second);
        QCOMPARE(readConfig(), original);

        QVERIFY(windows_->settings().setValue(u"ssh.config.allowEditing"_s, true));
        QVERIFY(!program_->call(u"session_save"_s, {{u"reference"_s, u"host::box"_s}, {u"session"_s, QJsonObject{{u"user"_s, u"me:secret"_s}}}}).second);

        const QJsonObject pending = program_->read(u"session_save"_s, {
            {u"reference"_s, u"host::box"_s},
            {u"session"_s, QJsonObject{{u"port"_s, 2299}}},
        });
        QCOMPARE(pending["saved"_L1].toBool(), false);
        QCOMPARE(pending["status"_L1].toString(), u"waiting_for_confirmation"_s);
        QCOMPARE(readConfig(), original);

        QTRY_VERIFY(openDialog(u"ConfigChangesDialog"_s) != nullptr);
        QQuickItem* writeButton = itemNamed(openDialog(u"ConfigChangesDialog"_s)->contentItem(), u"DialogAccept"_s);
        QVERIFY(writeButton != nullptr);
        QMetaObject::invokeMethod(writeButton, "click");
        QTRY_VERIFY(openDialog(u"ConfigChangesDialog"_s) == nullptr);

        const QByteArray updated = readConfig();
        QVERIFY(updated.contains("Port 2299") && updated.contains("# keep comment") && updated.contains("User me"));
    }

private:
    QString createSaved(const QJsonObject& fields)
    {
        return program_->read(u"session_save"_s, {{u"session"_s, fields}})["reference"_L1].toString();
    }

    void writeConfig(const QByteArray& bytes)
    {
        QFile file(directory_->filePath(u"ssh/config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
    }

    [[nodiscard]] QByteArray readConfig() const
    {
        QFile file(directory_->filePath(u"ssh/config"_s));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    [[nodiscard]] SessionsPage* sessionsPage() const
    {
        const QQuickItem* item = workspace_->content(windows_->model().panes(sessionsTab_).value(0));
        return item ? qobject_cast<SessionsPage*>(item->property("sessions").value<QObject*>()) : nullptr;
    }

    [[nodiscard]] QString paneText(const QString& shortPaneId) const
    {
        for (const TabId tab : windows_->model().tabs().keys()) {
            for (const PaneId pane : windows_->model().panes(tab)) {
                if (!pane.toString(QUuid::WithoutBraces).startsWith(shortPaneId, Qt::CaseInsensitive))
                    continue;
                const auto* terminal = qobject_cast<const TerminalPane*>(workspace_->content(pane));
                return terminal ? terminal->session().terminal()->access([](const terminal_core::Terminal& t) { return t.allText(); }) : QString();
            }
        }
        return {};
    }

    [[nodiscard]] static QQuickWindow* openDialog(const QString& name)
    {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top->isVisible() && top->objectName() == name)
                return qobject_cast<QQuickWindow*>(top);
        }
        return nullptr;
    }

    std::unique_ptr<QTemporaryDir> directory_;
    SshKey key_;
    QString keyFile_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    std::unique_ptr<AiAccess> access_;
    std::unique_ptr<AiProgram> program_;
    WindowId window_;
    TabId sessionsTab_;
};

QTEST_MAIN(AiSessionsTest)
#include "ai_sessions_test.moc"
