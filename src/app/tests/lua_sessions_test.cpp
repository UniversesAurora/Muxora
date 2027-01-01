// SPDX-License-Identifier: MIT
#include "page_items.hpp"
#include "script_services.hpp"
#include "script_services/sessions_api.hpp"
#include "scripting_setup.hpp"
#include "sessions_page.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "user_preferences.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"
#include "keys/ssh_key.hpp"
#include "ssh/remote_system.hpp"
#include "terminal/terminal_pane.hpp"

#include <lua_runtime/script_runtime.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>

#include <QDir>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QHostAddress>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTestEventLoop>
#include <memory>
#include <optional>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace muxora;
using namespace window_system;

namespace {

void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QHash<QString, int> ownedTypes(QObject& first, QObject& second)
{
    QSet<QObject*> visited;
    const auto visit = [&](auto&& recurse, QObject* object) -> void {
        if (!object || visited.contains(object))
            return;
        visited.insert(object);
        for (QObject* child : object->children())
            recurse(recurse, child);
    };
    visit(visit, &first);
    visit(visit, &second);
    QHash<QString, int> counts;
    for (QObject* object : visited)
        ++counts[QString::fromLatin1(object->metaObject()->className())];
    return counts;
}

QString luaQuote(const QString& value)
{
    QString escaped = value;
    escaped.replace(u'\\', u"\\\\"_s);
    escaped.replace(u'\'', u"\\'"_s);
    return u'\'' + escaped + u'\'';
}

} // namespace

class LuaSessionsTest final : public QObject {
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

        writeConfig("IdentityAgent none\n# keep comment\nHost box\n  HostName 127.0.0.1\n  User me\n  Port 2201\n  IdentityFile \""
                    + keyFile_.toUtf8() + "\"\n");

        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        TerminalSetup::declareSettings(windows_->settings());
        SshSetup::declareSettings(windows_->settings());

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

        preferences_ = std::make_unique<UserPreferences>(directory_->filePath(u"user"_s));
        scripting_ = std::make_unique<AppScriptingSetup>(windows_.get(), *preferences_);
        scripting_->setWorkspace(workspace_.get());
        scripting_->sessions()->setSources({
            .catalog = &ssh_->catalog(),
            .profiles = &terminals_->profiles(),
            .saveHost = [this](const QString& existing, const AppSessionStore::Session& session) {
                return ssh_->configEditor().saveHost(existing, session);
            },
            .removeHost = [this](const QString& host) { return ssh_->configEditor().removeHost(host); },
            .rememberServer = [this](const QString& reference) { ssh_->remember(reference); },
        });
        connect(terminals_, &TerminalSetup::terminalCreated, scripting_->sessions(), &SessionsApi::terminalCreated);
        connect(ssh_, &SshSetup::loginWaits, scripting_->sessions(), &SessionsApi::loginWaits);

        QSignalSpy initialized(scripting_.get(), &AppScriptingSetup::initialized);
        scripting_->start();
        QTRY_COMPARE(initialized.size(), 1);

        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        sessionsTab_ = windows_->addTab(window_, {u"Sessions"_s, u"sessions"_s, {}});
        QTRY_VERIFY(sessionsPage() != nullptr);
    }

    void cleanup()
    {
        closePopups();
        scripting_.reset();
        preferences_.reset();
        workspace_.reset();
        windows_.reset();
        directory_.reset();
    }

    void listsAndGetsSessionsAndLocalProfilesWithoutSecrets()
    {
        const auto result = evalLua(QStringLiteral(R"lua(
            local ref, saved = muxora.sessions.new({
              name = 'Prod Web',
              folder = 'Prod/Cluster',
              host = '127.0.0.1',
              user = 'deploy',
              port = 2222,
              favorite = true,
              options = { 'IdentityFile ' .. %1, 'Compression yes' },
              settings = { ['terminal.fontSize'] = 15 },
            })
            assert(saved == true)
            local list = muxora.sessions.list()
            local detail = muxora.sessions.get(ref)
            local hostDetail = muxora.sessions.get('host::box')
            local locals = muxora.local_terminals.list()
            return {
              ref = ref,
              list = list,
              detail = detail,
              hostDetail = hostDetail,
              locals = locals,
              portIsInteger = math.type(detail.port) == 'integer',
            }
        )lua").arg(luaQuote(u'"' + keyFile_ + u'"')));
        QVERIFY2(result.ok, qPrintable(result.error));

        const QVariantMap out = result.values.value(0).toMap();
        QVERIFY(out.value(u"portIsInteger"_s).toBool());

        const QVariantList list = out.value(u"list"_s).toList();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].toMap().value(u"reference"_s).toString(), out.value(u"ref"_s).toString());
        QCOMPARE(list[0].toMap().value(u"folder"_s).toString(), u"Prod/Cluster"_s);
        QCOMPARE(list[0].toMap().value(u"address"_s).toString(), u"deploy@127.0.0.1:2222"_s);
        QCOMPARE(list[0].toMap().value(u"favorite"_s).toBool(), true);
        QCOMPARE(list[1].toMap().value(u"reference"_s).toString(), u"host::box"_s);
        QCOMPARE(list[1].toMap().value(u"address"_s).toString(), u"me@127.0.0.1:2201"_s);

        const QVariantMap detail = out.value(u"detail"_s).toMap();
        QCOMPARE(detail.value(u"settings"_s).toMap().value(u"terminal.fontSize"_s).toInt(), 15);
        QVERIFY(detail.value(u"options"_s).toStringList().contains(u"Compression yes"_s));
        QVERIFY(!QDebug::toString(detail).contains(u"PRIVATE KEY"_s));
        QVERIFY(!QDebug::toString(out.value(u"hostDetail"_s)).contains(QString::fromLatin1(key_.privateKey.left(24))));

        const QVariantList locals = out.value(u"locals"_s).toList();
        QCOMPARE(locals.size(), 1);
        const QVariantMap local = locals.first().toMap();
        QCOMPARE(local.value(u"id"_s).toString(), u"cmd"_s);
        QCOMPARE(local.value(u"default"_s).toBool(), true);
        QVERIFY(!local.contains(u"environment"_s));
        QVERIFY(!QDebug::toString(local).contains(u"super-secret-env-token"_s));
    }

    void createdSessionAppearsInSessionsPageAndDeletesCleanly()
    {
        const auto created = evalLua(uR"lua(
            local ref, saved = muxora.sessions.new({
              name = 'Staging App',
              folder = 'Staging',
              host = '127.0.0.1',
              user = 'ops',
              port = 2222,
            })
            assert(saved == true)
            return ref
        )lua"_s);
        QVERIFY2(created.ok, qPrintable(created.error));
        const QString ref = created.values.value(0).toString();

        SessionsPage* page = sessionsPage();
        QStringList shownNames;
        for (int row = 0; row < page->rowCount(); ++row)
            shownNames << page->data(page->index(row, 0), Qt::UserRole + 1).toString();
        QVERIFY(shownNames.contains(u"Staging"_s) && shownNames.contains(u"Staging App"_s));

        const auto deleted = evalLua(QStringLiteral("return muxora.sessions.delete(%1)").arg(luaQuote(ref)));
        QVERIFY2(deleted.ok, qPrintable(deleted.error));
        QCOMPARE(deleted.values.value(0).toBool(), true);
        QVERIFY(ssh_->catalog().sessions().sessions().isEmpty());
    }

    void updatesOnlyGivenFieldKeepingAllOthersIntact()
    {
        const auto updated = evalLua(uR"lua(
            local ref = muxora.sessions.new({
              name = 'Database',
              folder = 'Core',
              host = '127.0.0.1',
              user = 'dbadmin',
              port = 2200,
              jumps = { 'jump@127.0.0.1:2201' },
              favorite = true,
              options = { 'Compression yes' },
              settings = { ['terminal.scrollbackLines'] = 5000 },
            })
            assert(muxora.sessions.update(ref, { port = 2299 }))
            return muxora.sessions.get(ref)
        )lua"_s);
        QVERIFY2(updated.ok, qPrintable(updated.error));

        const QVariantMap after = updated.values.value(0).toMap();
        QCOMPARE(after.value(u"name"_s).toString(), u"Database"_s);
        QCOMPARE(after.value(u"folder"_s).toString(), u"Core"_s);
        QCOMPARE(after.value(u"host"_s).toString(), u"127.0.0.1"_s);
        QCOMPARE(after.value(u"user"_s).toString(), u"dbadmin"_s);
        QCOMPARE(after.value(u"port"_s).toInt(), 2299);
        QCOMPARE(after.value(u"jumps"_s).toStringList(), QStringList{u"jump@127.0.0.1:2201"_s});
        QCOMPARE(after.value(u"favorite"_s).toBool(), true);
        QCOMPARE(after.value(u"options"_s).toStringList(), QStringList{u"Compression yes"_s});
        QCOMPARE(after.value(u"settings"_s).toMap().value(u"terminal.scrollbackLines"_s).toInt(), 5000);
    }

    void enforcesAllowEditingAndConfirmationForOpenSshConfig()
    {
        const QByteArray original = readConfig();

        const auto blocked = evalLua(uR"lua(
            local ok1, err1 = pcall(muxora.sessions.update, 'host::box', { port = 2299 })
            local ok2, err2 = pcall(muxora.sessions.new, { kind = 'ssh_config', name = 'added', host = '127.0.0.1' })
            local ok3, err3 = pcall(muxora.sessions.delete, 'host::box')
            return { ok1 = ok1, err1 = err1, ok2 = ok2, err2 = err2, ok3 = ok3, err3 = err3 }
        )lua"_s);
        QVERIFY2(blocked.ok, qPrintable(blocked.error));
        const QVariantMap res = blocked.values.value(0).toMap();
        QVERIFY(!res.value(u"ok1"_s).toBool());
        QVERIFY(!res.value(u"ok2"_s).toBool());
        QVERIFY(!res.value(u"ok3"_s).toBool());
        QVERIFY(res.value(u"err1"_s).toString().contains(u"ssh.config.allowEditing"_s));
        QCOMPARE(readConfig(), original);

        QVERIFY(windows_->settings().setValue(u"ssh.config.allowEditing"_s, true));

        const auto pending = evalLua(u"return muxora.sessions.update('host::box', { port = 2299 })"_s);
        QVERIFY2(pending.ok, qPrintable(pending.error));
        QCOMPARE(pending.values.value(0).toBool(), false);
        QCOMPARE(readConfig(), original);

        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"ConfigChangesDialog"_s)) != nullptr);
        QQuickItem* writeButton = itemNamed(dialog->contentItem(), u"DialogAccept"_s);
        QVERIFY(writeButton != nullptr);
        QMetaObject::invokeMethod(writeButton, "click");
        QTRY_VERIFY(openDialog(u"ConfigChangesDialog"_s) == nullptr);

        const QByteArray updated = readConfig();
        QVERIFY(updated.contains("Port 2299") && updated.contains("# keep comment") && updated.contains("User me"));
    }

    void opensLocalTerminalWithProfileInDirectoryBesidePane()
    {
        const QString startDir = directory_->filePath(u"work-dir"_s);
        QVERIFY(QDir().mkpath(startDir));
        const QString sessionsPane = windows_->model().panes(sessionsTab_).first().toString(QUuid::WithoutBraces);

        const auto opened = evalLua(QStringLiteral(R"lua(
            local res = muxora.local_terminals.open('cmd', {
              place = 'right',
              pane = %1,
              directory = %2,
            })
            return res
        )lua").arg(luaQuote(sessionsPane), luaQuote(startDir)));
        QVERIFY2(opened.ok, qPrintable(opened.error));

        const QVariantMap facts = opened.values.value(0).toMap();
        QCOMPARE(facts.value(u"status"_s).toString(), u"connected"_s);
        QCOMPARE(windows_->model().panes(sessionsTab_).size(), 2);

        const PaneId paneId(facts.value(u"pane"_s).toString());
        QTRY_VERIFY(paneText(paneId).contains(u'>'));
        const auto sent = evalLua(QStringLiteral(R"lua(
            assert(muxora.terminal.send(%1, 'cd'))
            assert(muxora.terminal.send_keys(%1, 'enter'))
            return true
        )lua").arg(luaQuote(facts.value(u"pane"_s).toString())));
        QVERIFY2(sent.ok, qPrintable(sent.error));
        QTRY_VERIFY2(paneText(paneId).contains(QDir::toNativeSeparators(startDir), Qt::CaseInsensitive),
                     qPrintable(paneText(paneId)));
    }

    void emitsFailedEventWhenConnectingToClosedLocalPort()
    {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 closedPort = probe.serverPort();
        probe.close();

        const auto reply = evalLua(QStringLiteral(R"lua(
            _G.failedEvents = {}
            muxora.events.on('session.failed', function(ctx, ev)
              _G.failedEvents[#_G.failedEvents + 1] = ev.data
            end)
            return muxora.sessions.connect('me@127.0.0.1:%1')
        )lua").arg(closedPort));
        QVERIFY2(reply.ok, qPrintable(reply.error));

        const QVariantMap opened = reply.values.value(0).toMap();
        QCOMPARE(opened.value(u"status"_s).toString(), u"disconnected"_s);
        QVERIFY(!opened.value(u"error"_s).toString().isEmpty());

        QTRY_COMPARE(evalLua(u"return #_G.failedEvents"_s).values.value(0).toInt(), 1);
        const QVariantMap event = evalLua(u"return _G.failedEvents[1]"_s).values.value(0).toMap();
        QCOMPARE(event.value(u"pane"_s).toString(), opened.value(u"pane"_s).toString());
        QCOMPARE(event.value(u"error"_s).toString(), opened.value(u"error"_s).toString());
    }

    void emitsLoginRequiredEventWhenServerRequestsPassword()
    {
        QVERIFY(windows_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        SshTestServer server(directory_->filePath(u"pw_host_key"_s),
                             SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run});

        const auto reply = evalLua(QStringLiteral(R"lua(
            _G.loginEvents = {}
            muxora.events.on('session.login_required', function(ctx, ev)
              _G.loginEvents[#_G.loginEvents + 1] = ev.data
            end)
            return muxora.sessions.connect('me@127.0.0.1:%1')
        )lua").arg(server.port()));
        QVERIFY2(reply.ok, qPrintable(reply.error));

        const QVariantMap opened = reply.values.value(0).toMap();
        QCOMPARE(opened.value(u"status"_s).toString(), u"waiting_for_login"_s);
        QCOMPARE(server.logins(), 0);
        QTRY_VERIFY(openDialog(u"SshQuestionDialog"_s) != nullptr);

        QTRY_COMPARE(evalLua(u"return #_G.loginEvents"_s).values.value(0).toInt(), 1);
        const QVariantMap event = evalLua(u"return _G.loginEvents[1]"_s).values.value(0).toMap();
        QCOMPARE(event.value(u"pane"_s).toString(), opened.value(u"pane"_s).toString());

        closePopups();
        QVERIFY(windows_->closeTab(TabId(opened.value(u"tab"_s).toString())));
        QTRY_COMPARE(server.connections(), 0);
    }

    void connectsDisconnectsAndReconnectsWithLifecycleEvents()
    {
        QVERIFY(windows_->settings().setValue(u"ssh.askForNewHosts"_s, false));
        SshTestServer server(
            directory_->filePath(u"host_key"_s),
            SshTestServer::Accepts{
                .publicKey = key_.publicKey.text.section(u' ', 1).toLatin1(),
                .commands = SshTestServer::Commands::Run,
                .answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
                    if (command == remoteSystemCommand())
                        return QByteArray();
                    return std::nullopt;
                },
            });

        const auto connected = evalLua(QStringLiteral(R"lua(
            _G.sessionTrace = {}
            muxora.events.on('session.connected', function(_, ev)
              _G.sessionTrace[#_G.sessionTrace + 1] = 'connected:' .. ev.data.pane
            end)
            muxora.events.on('session.disconnected', function(_, ev)
              _G.sessionTrace[#_G.sessionTrace + 1] = 'disconnected:' .. ev.data.pane
            end)
            local ref = muxora.sessions.new({
              name = 'App Server',
              host = '127.0.0.1',
              user = 'ops',
              port = %1,
              options = { 'IdentityFile ' .. %2, 'StrictHostKeyChecking no' },
            })
            local res = muxora.sessions.connect(ref)
            assert(res.status == 'connected')
            assert(muxora.terminal.send(res.pane, 'first'))
            assert(muxora.terminal.send_keys(res.pane, 'enter'))
            return res
        )lua").arg(server.port()).arg(luaQuote(u'"' + keyFile_ + u'"')));
        QVERIFY2(connected.ok, qPrintable(connected.error));

        const QVariantMap first = connected.values.value(0).toMap();
        const QString pane = first.value(u"pane"_s).toString();
        const PaneId paneId(pane);
        QCOMPARE(server.logins(), 1);
        QTRY_VERIFY(paneText(paneId).contains(u"[first]"_s));
        QTRY_COMPARE(evalLua(u"return _G.sessionTrace"_s).values.value(0).toStringList(),
                     (QStringList{u"connected:"_s + pane}));

        const auto disconnected = evalLua(QStringLiteral("return muxora.sessions.disconnect(%1)").arg(luaQuote(pane)));
        QVERIFY2(disconnected.ok, qPrintable(disconnected.error));
        QCOMPARE(disconnected.values.value(0).toBool(), true);
        QTRY_COMPARE(server.connections(), 0);
        QTRY_COMPARE(evalLua(u"return _G.sessionTrace"_s).values.value(0).toStringList(),
                     (QStringList{u"connected:"_s + pane, u"disconnected:"_s + pane}));

        const auto reconnected = evalLua(QStringLiteral(R"lua(
            local res = muxora.sessions.reconnect(%1)
            assert(res.status == 'connected')
            assert(muxora.terminal.send(%1, 'second'))
            assert(muxora.terminal.send_keys(%1, 'enter'))
            return res
        )lua").arg(luaQuote(pane)));
        QVERIFY2(reconnected.ok, qPrintable(reconnected.error));
        QCOMPARE(server.logins(), 2);
        QTRY_VERIFY(paneText(paneId).contains(u"[second]"_s));
        QTRY_COMPARE(evalLua(u"return _G.sessionTrace"_s).values.value(0).toStringList(),
                     (QStringList{u"connected:"_s + pane, u"disconnected:"_s + pane, u"connected:"_s + pane}));

        QVERIFY(windows_->closeTab(TabId(first.value(u"tab"_s).toString())));
        QTRY_COMPARE(server.connections(), 0);
    }

    void reloadAndUnloadReleaseWaitsTimersConnectionsAndCallbacks()
    {
        // Hold an accepted TCP socket silent so SSH banner exchange stays pending while reload cancels the wait.
        QTcpServer silentServer;
        QVERIFY(silentServer.listen(QHostAddress::LocalHost, 0));
        QList<QPointer<QTcpSocket>> heldSockets;
        connect(&silentServer, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket* socket = silentServer.nextPendingConnection())
                heldSockets.append(socket);
        });

        settle();
        const auto unloadedTypes = ownedTypes(*windows_, *scripting_);
        const QString initPath = scripting_->configurationFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(initPath).absolutePath()));
        const auto writeInit = [&] {
            QFile initFile(initPath);
            if (!initFile.open(QIODevice::WriteOnly))
                return false;
            initFile.write(R"lua(
                muxora.events.on('session.connected', function() end)
                muxora.events.on('session.disconnected', function() end)
                muxora.events.on('session.login_required', function() end)
                muxora.events.on('session.failed', function() end)
            )lua");
            return true;
        };

        QSignalSpy initialized(scripting_.get(), &AppScriptingSetup::initialized);
        QSignalSpy diagnostics(scripting_.get(), &AppScriptingSetup::diagnostic);
        QVERIFY(writeInit());
        QVERIFY(scripting_->reload());
        QTRY_COMPARE(initialized.size(), 1);
        QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

        QHash<QString, int> steadyTypes;
        for (int generation = 1; generation <= 5; ++generation) {
            QCOMPARE(scripting_->host()->runtime()->retainedCallbacks(), 4);
            if (generation == 2)
                steadyTypes = ownedTypes(*windows_, *scripting_);
            else if (generation > 2)
                QCOMPARE(ownedTypes(*windows_, *scripting_), steadyTypes);

            // Use a distinct user per generation so ssh_connections::open never waits on the prior attempt.
            const int acceptedBefore = int(heldSockets.size());
            QVERIFY(scripting_->host()->run(
                        QStringLiteral("return muxora.sessions.connect('u%1@127.0.0.1:%2')")
                            .arg(generation)
                            .arg(silentServer.serverPort()),
                        u"@pending"_s, windows_->context(window_)) != 0);
            QTRY_COMPARE(scripting_->sessions()->activeCount(), 1);
            QTRY_VERIFY(heldSockets.size() > acceptedBefore);

            if (generation < 5)
                QVERIFY(writeInit());
            else
                QVERIFY(QFile::remove(initPath));
            QVERIFY(scripting_->reload());
            // Reload itself must cancel the active wait before the connecting tab is closed.
            QCOMPARE(scripting_->sessions()->activeCount(), 0);
            QTRY_COMPARE(initialized.size(), generation + 1);
            QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

            for (const TabId tab : windows_->model().orderedTabs(window_)) {
                if (tab != sessionsTab_)
                    QVERIFY(windows_->closeTab(tab));
            }
            for (const auto& socket : std::exchange(heldSockets, {})) {
                if (socket)
                    socket->abort();
            }
            settle();
        }

        QCOMPARE(diagnostics.size(), 0);
        QCOMPARE(scripting_->sessions()->activeCount(), 0);
        QCOMPARE(scripting_->host()->runtime()->memoryBytes(), 0ULL);
        QCOMPARE(scripting_->host()->runtime()->retainedCallbacks(), 0);
        QCOMPARE(scripting_->host()->runtime()->suspendedJobs(), 0);
        QCOMPARE(scripting_->host()->runtime()->pendingJobs(), 0);
        for (const QVariant& count : scripting_->host()->resourceCounts())
            QCOMPARE(count.toLongLong(), 0);
        QCOMPARE(ownedTypes(*windows_, *scripting_), unloadedTypes);
    }

private:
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

    [[nodiscard]] QString paneText(PaneId paneId) const
    {
        const auto* terminal = qobject_cast<const TerminalPane*>(workspace_->content(paneId));
        return terminal ? terminal->session().terminal()->access([](const terminal_core::Terminal& t) { return t.allText(); }) : QString();
    }

    [[nodiscard]] static QQuickWindow* openDialog(const QString& name)
    {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top->isVisible() && top->objectName() == name)
                return qobject_cast<QQuickWindow*>(top);
        }
        return nullptr;
    }

    void closePopups() const
    {
        const QQuickWindow* main = (windows_ && workspace_ && !window_.isNull()) ? workspace_->window(window_) : nullptr;
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top != main && top->isVisible())
                top->close();
        }
    }

    lua_runtime::ScriptResult evalLua(const QString& source)
    {
        lua_runtime::ScriptRuntime* runtime = scripting_->host()->runtime();
        std::optional<lua_runtime::ScriptResult> outcome;
        QTestEventLoop loop;
        quint64 expectedJob = 0;
        const auto conn = connect(runtime, &lua_runtime::ScriptRuntime::finished, this,
                                  [&](quint64 jobId, const lua_runtime::ScriptResult& result) {
                                      if (jobId == expectedJob) {
                                          outcome = result;
                                          loop.exitLoop();
                                      }
                                  });
        expectedJob = scripting_->host()->run(source, u"@test"_s, windows_->context(window_));
        if (expectedJob == 0) {
            disconnect(conn);
            return {false, {}, u"Failed to enqueue Lua job"_s};
        }
        loop.enterLoop(15s);
        disconnect(conn);
        return outcome ? *outcome : lua_runtime::ScriptResult{false, {}, u"Timed out waiting for Lua job"_s};
    }

    std::unique_ptr<QTemporaryDir> directory_;
    SshKey key_;
    QString keyFile_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    std::unique_ptr<UserPreferences> preferences_;
    std::unique_ptr<AppScriptingSetup> scripting_;
    WindowId window_;
    TabId sessionsTab_;
};

QTEST_MAIN(LuaSessionsTest)
#include "lua_sessions_test.moc"
