// SPDX-License-Identifier: MIT
#include "files/local_files.hpp"
#include "files_page.hpp"
#include "files_setup.hpp"
#include "page_items.hpp"
#include "script_services.hpp"
#include "script_services/sessions_api.hpp"
#include "script_services/sftp_api.hpp"
#include "scripting_setup.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "trashed_file.hpp"
#include "transfers_page.hpp"
#include "user_preferences.hpp"

#include "../../ssh/tests/ssh_test_server.hpp"

#include <lua_runtime/script_runtime.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTestEventLoop>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace muxora;
using namespace window_system;

namespace {

QString luaQuote(const QString& value)
{
    QString escaped = value;
    escaped.replace(u'\\', u"\\\\"_s);
    escaped.replace(u'\'', u"\\'"_s);
    escaped.replace(u'\n', u"\\n"_s);
    return u'\'' + escaped + u'\'';
}

QVariantMap entryNamed(const QVariantList& files, const QString& name)
{
    for (const QVariant& item : files) {
        const QVariantMap map = item.toMap();
        if (map.value(u"name"_s).toString() == name)
            return map;
    }
    return {};
}

} // namespace

class LuaSftpTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        for (const QString& folder : {u"server/docs"_s, u"here/sub"_s, u"state"_s, u"user"_s, u"ssh"_s})
            QVERIFY(QDir(directory_->path()).mkpath(folder));
        put(u"server/a.txt"_s, "from the server\nsecond line\n");
        put(u"server/docs/readme.md"_s, "# Docs\n");
        put(u"here/b.txt"_s, "from here\n");

        server_ = std::make_unique<SshTestServer>(
            directory_->filePath(u"host_key"_s),
            SshTestServer::Accepts{.password = "secret",
                                   .commands = SshTestServer::Commands::Run,
                                   .files = directory_->filePath(u"server"_s),
                                   .posixRename = true});
        put(u"ssh/config"_s,
            "IdentityAgent none\nStrictHostKeyChecking no\nUserKnownHostsFile none\n"
            "Host box\n  HostName 127.0.0.1\n  User me\n  Port "
                + QByteArray::number(server_->port()) + "\n");

        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        TerminalSetup::declareSettings(windows_->settings());
        SshSetup::declareSettings(windows_->settings());
        FilesSetup::declareSettings(windows_->settings());

        terminals_ = new TerminalSetup(*windows_, *workspace_, {}, directory_->filePath(u"user"_s));
        ssh_ = new SshSetup(*windows_, *workspace_, *terminals_, QuickWorkspace::engine(),
                            directory_->filePath(u"user"_s), directory_->filePath(u"state"_s),
                            directory_->filePath(u"ssh"_s));
        files_ = new FilesSetup(*windows_, *workspace_, *ssh_, QuickWorkspace::engine(),
                                directory_->filePath(u"state"_s));
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) {
            if (QQuickItem* terminal = terminals_->create(tab, pane))
                return terminal;
            if (QQuickItem* page = files_->create(tab, pane))
                return page;
            return ssh_->create(tab, pane);
        });

        preferences_ = std::make_unique<UserPreferences>(directory_->filePath(u"user"_s));
        scripting_ = std::make_unique<AppScriptingSetup>(windows_.get(), *preferences_);
        scripting_->setWorkspace(workspace_.get());
        scripting_->sessions()->setSources({
            .catalog = &ssh_->catalog(),
            .profiles = &terminals_->profiles(),
            .saveHost = [this](const QString& existing, const AppSessionStore::Session& session) { return ssh_->configEditor().saveHost(existing, session); },
            .removeHost = [this](const QString& host) { return ssh_->configEditor().removeHost(host); },
            .rememberServer = [this](const QString& reference) { ssh_->remember(reference); },
        });
        connect(terminals_, &TerminalSetup::terminalCreated, scripting_->sessions(), &SessionsApi::terminalCreated);
        connect(ssh_, &SshSetup::loginWaits, scripting_->sessions(), &SessionsApi::loginWaits);

        scripting_->sftp()->setSources({
            .transfers = &files_->transfers(),
            .place = [this](const QString& id) { return files_->place(id); },
            .questionAbout = [this](const QString& id) { return files_->questionAbout(id); },
            .refresh = [this](const QString& id, const std::optional<FilePath>& folder) { files_->refresh(id, folder); },
        });
        connect(files_, &FilesSetup::placeAsks, scripting_->sftp(), &SftpApi::placeAsks);

        QSignalSpy initialized(scripting_.get(), &AppScriptingSetup::initialized);
        scripting_->start();
        QTRY_COMPARE(initialized.size(), 1);

        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        QTRY_VERIFY(workspace_->window(window_) != nullptr);
    }

    void cleanup()
    {
        closePopups();
        scripting_.reset();
        preferences_.reset();
        if (files_)
            files_->stop();
        workspace_.reset();
        windows_.reset();
        server_.reset();
        directory_.reset();
    }

    void reportsLoginWaitWithoutBlockingThenListsAndFiltersFolder()
    {
        const auto waiting = evalLua(uR"lua(
            local ok1, err1 = pcall(muxora.sftp.list, 'box', '/')
            local ok2, err2 = pcall(muxora.sftp.list, 'box', '/')
            return { ok1 = ok1, err1 = tostring(err1), ok2 = ok2, err2 = tostring(err2) }
        )lua"_s);
        QVERIFY2(waiting.ok, qPrintable(waiting.error));
        const QVariantMap waitMap = waiting.values.value(0).toMap();
        QVERIFY(!waitMap.value(u"ok1"_s).toBool());
        QVERIFY(!waitMap.value(u"ok2"_s).toBool());
        QVERIFY2(waitMap.value(u"err1"_s).toString().contains(u"log in"_s, Qt::CaseInsensitive),
                 qPrintable(waitMap.value(u"err1"_s).toString()));
        QCOMPARE(waitMap.value(u"err2"_s).toString(), waitMap.value(u"err1"_s).toString());

        answerPassword();

        QVariantMap root;
        QVERIFY(QTest::qWaitFor([&] {
            const auto res = evalLua(u"return muxora.sftp.list('box', '/')"_s);
            if (!res.ok)
                return false;
            root = res.values.value(0).toMap();
            return root.contains(u"files"_s);
        }));
        QCOMPARE(root.value(u"place"_s).toString(), u"box"_s);
        QCOMPARE(root.value(u"path"_s).toString(), u"/"_s);
        QCOMPARE(root.value(u"total"_s).toInt(), 2);

        const QVariantList entries = root.value(u"files"_s).toList();
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].toMap().value(u"name"_s).toString(), u"docs"_s);
        QCOMPARE(entries[0].toMap().value(u"kind"_s).toString(), u"directory"_s);
        const QVariantMap aTxt = entryNamed(entries, u"a.txt"_s);
        QCOMPARE(aTxt.value(u"kind"_s).toString(), u"file"_s);
        QCOMPARE(aTxt.value(u"size"_s).toLongLong(), 28LL);
        QCOMPARE(aTxt.value(u"permissions"_s).toString(), u"644"_s);
        QVERIFY(QDateTime::fromString(aTxt.value(u"modified"_s).toString(), Qt::ISODate).isValid());

        const TabId sshTab = windows_->addTab(
            window_, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}}});
        const QString sshPaneId = windows_->model().panes(sshTab).first().toString(QUuid::WithoutBraces);

        const auto fromActivePane = evalLua(u"return muxora.sftp.list()"_s);
        QVERIFY2(fromActivePane.ok, qPrintable(fromActivePane.error));
        const QVariantMap activeList = fromActivePane.values.value(0).toMap();
        QCOMPARE(activeList.value(u"place"_s).toString(), u"box"_s);
        QCOMPARE(activeList.value(u"path"_s).toString(), u"/docs"_s);
        QCOMPARE(activeList.value(u"pane"_s).toString(), sshPaneId);
        QCOMPARE(entryNamed(activeList.value(u"files"_s).toList(), u"readme.md"_s).value(u"size"_s).toLongLong(), 7LL);

        for (int i = 0; i < 6; ++i)
            put(u"here/sub/item_%1.%2"_s.arg(i).arg(i % 2 == 0 ? u"log"_s : u"tmp"_s), "payload");
        const QString subDir = directory_->filePath(u"here/sub"_s);

        const auto filtered = evalLua(QStringLiteral(R"lua(
            local logs = muxora.sftp.list('local', %1, { mask = '*.log' })
            local slice = muxora.sftp.list('local', %1, { from = 2, limit = 2 })
            return { logs = logs, slice = slice }
        )lua")
                                          .arg(luaQuote(subDir)));
        QVERIFY2(filtered.ok, qPrintable(filtered.error));
        const QVariantMap filteredMap = filtered.values.value(0).toMap();
        QCOMPARE(filteredMap.value(u"logs"_s).toMap().value(u"total"_s).toInt(), 3);
        QCOMPARE(filteredMap.value(u"logs"_s).toMap().value(u"files"_s).toList().size(), 3);
        QCOMPARE(filteredMap.value(u"slice"_s).toMap().value(u"total"_s).toInt(), 6);
        QCOMPARE(filteredMap.value(u"slice"_s).toMap().value(u"from"_s).toInt(), 2);
        QCOMPARE(filteredMap.value(u"slice"_s).toMap().value(u"files"_s).toList().size(), 2);
    }

    void createsFoldersRenamesMovesAndDeletesOnServerAndLocally()
    {
        logIntoServer();
        const TabId filesTab = openFilesTab(u"box"_s);
        QTRY_VERIFY(hasRow(filesTab, u"a.txt"_s));

        const QString localWork = directory_->filePath(u"here/local_work"_s);
        const QString trashRel = u"here/muxora-lua-trash-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces) + u".txt"_s;
        const QString trashPath = directory_->filePath(trashRel);
        const auto cleanTrash = qScopeGuard([&] { purgeTrashedTestFile(trashPath); });
        put(trashRel, "recycle-me");

        const auto changed = evalLua(QStringLiteral(R"lua(
            local created = muxora.sftp.make_folder('box', '/work/nested')
            local renamed = muxora.sftp.rename('box', '/a.txt', 'a_renamed.txt')
            local moved = muxora.sftp.rename('box', '/a_renamed.txt', '/work/nested')
            local listed = muxora.sftp.list('box', '/work/nested')

            local badEmpty1 = pcall(muxora.sftp.delete, 'box', '')
            local badEmpty2 = pcall(muxora.sftp.delete, 'box', '   ')
            local badPlace = pcall(muxora.sftp.list, 'nonexistent://place')

            local localDir = muxora.sftp.make_folder('local', %1)
            local localRenamed = muxora.sftp.rename('local', %2, 'renamed_trash.txt')
            local localDeleted = muxora.sftp.delete('local', localRenamed.to)

            return {
              created = created,
              renamed = renamed,
              moved = moved,
              listed = listed,
              badEmpty1 = badEmpty1,
              badEmpty2 = badEmpty2,
              badPlace = badPlace,
              localDir = localDir,
              localDeleted = localDeleted,
            }
        )lua")
                                         .arg(luaQuote(localWork), luaQuote(trashPath)));
        QVERIFY2(changed.ok, qPrintable(changed.error));

        const QVariantMap out = changed.values.value(0).toMap();
        QCOMPARE(out.value(u"created"_s).toMap().value(u"path"_s).toString(), u"/work/nested"_s);
        QCOMPARE(out.value(u"renamed"_s).toMap().value(u"to"_s).toString(), u"/a_renamed.txt"_s);
        QCOMPARE(out.value(u"moved"_s).toMap().value(u"to"_s).toString(), u"/work/nested/a_renamed.txt"_s);
        QCOMPARE(out.value(u"listed"_s).toMap().value(u"total"_s).toInt(), 1);
        QVERIFY(!out.value(u"badEmpty1"_s).toBool());
        QVERIFY(!out.value(u"badEmpty2"_s).toBool());
        QVERIFY(!out.value(u"badPlace"_s).toBool());
        QVERIFY(QFileInfo(localWork).isDir());
        QCOMPARE(read(u"server/work/nested/a_renamed.txt"_s), "from the server\nsecond line\n");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/a.txt"_s)));
        QTRY_VERIFY(hasRow(filesTab, u"work"_s));

        const QString renamedTrashPath = out.value(u"localDeleted"_s).toMap().value(u"path"_s).toString();
        const auto cleanRenamedTrash = qScopeGuard([&] { purgeTrashedTestFile(renamedTrashPath); });
        QCOMPARE(out.value(u"localDeleted"_s).toMap().value(u"recoverable"_s).toBool(), true);
        QVERIFY(!QFileInfo::exists(renamedTrashPath));

        const auto removedServer = evalLua(u"return muxora.sftp.delete('box', '/work')"_s);
        QVERIFY2(removedServer.ok, qPrintable(removedServer.error));
        QCOMPARE(removedServer.values.value(0).toMap().value(u"recoverable"_s).toBool(), false);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/work"_s)));
        QTRY_VERIFY(!hasRow(filesTab, u"work"_s));
    }

    void uploadsAndDownloadsThroughTransferQueuePreservingBytes()
    {
        logIntoServer();
        const TabId transfersTab = windows_->addTab(window_, {u"Transfers"_s, TransfersPage::contentType, {}});
        const PaneId transfersPane = windows_->model().panes(transfersTab).first();
        QTRY_VERIFY(workspace_->content(transfersPane) != nullptr);
        auto* transfersPage = qobject_cast<TransfersPage*>(
            workspace_->content(transfersPane)->property("transfers").value<QObject*>());
        QVERIFY(transfersPage != nullptr);

        QByteArray binaryPayload;
        binaryPayload.reserve(150 * 1024);
        for (int i = 0; i < 150 * 1024; ++i)
            binaryPayload.append(char((i * 131 + 17) & 0xff));
        put(u"here/archive.bin"_s, binaryPayload);
        put(u"here/sub/notes.txt"_s, "UTF-8 中文内容\nline 2\n");

        const QString localArchive = directory_->filePath(u"here/archive.bin"_s);
        const QString localSub = directory_->filePath(u"here/sub"_s);
        const QString downloadDir = directory_->filePath(u"here/downloaded"_s);
        QVERIFY(QDir().mkpath(downloadDir));
        const QString downloadedNamed = directory_->filePath(u"here/downloaded/server_a.txt"_s);

        const auto result = evalLua(QStringLiteral(R"lua(
            local upBatch = muxora.sftp.upload('box', { %1, %2 }, '/docs')
            assert(upBatch.state == 'done', upBatch.error or upBatch.state)

            local upNamed = muxora.sftp.upload('box', %1, '/docs/custom.bin', { when_exists = 'replace' })
            assert(upNamed.state == 'done', upNamed.error or upNamed.state)

            local downFolder = muxora.sftp.download('box', '/docs/sub', %3)
            assert(downFolder.state == 'done', downFolder.error or downFolder.state)

            local downNamed = muxora.sftp.download('box', '/a.txt', %4)
            assert(downNamed.state == 'done', downNamed.error or downNamed.state)

            return {
              upBatch = upBatch,
              upNamed = upNamed,
              downFolder = downFolder,
              downNamed = downNamed,
            }
        )lua")
                                        .arg(luaQuote(localArchive), luaQuote(localSub), luaQuote(downloadDir), luaQuote(downloadedNamed)));
        QVERIFY2(result.ok, qPrintable(result.error));

        QCOMPARE(read(u"server/docs/archive.bin"_s), binaryPayload);
        QCOMPARE(read(u"server/docs/custom.bin"_s), binaryPayload);
        QCOMPARE(read(u"server/docs/sub/notes.txt"_s), "UTF-8 中文内容\nline 2\n");
        QCOMPARE(read(u"here/downloaded/sub/notes.txt"_s), "UTF-8 中文内容\nline 2\n");
        QCOMPARE(read(u"here/downloaded/server_a.txt"_s), "from the server\nsecond line\n");
        QTRY_COMPARE(transfersPage->rowCount(), 4);
    }

    void tellsOfProgressAtMostTenTimesASecondUntilDone()
    {
        logIntoServer();
        QVERIFY(QDir(directory_->path()).mkpath(u"server/batch"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"here/batch"_s));

        constexpr int fileCount = 16;
        const QByteArray eachBytes(24 * 1024, 'Z');
        QStringList luaPaths;
        for (int i = 0; i < fileCount; ++i) {
            const QString rel = u"here/batch/part_%1.dat"_s.arg(i, 2, 10, u'0');
            put(rel, eachBytes);
            luaPaths << luaQuote(directory_->filePath(rel));
        }
        QVERIFY(windows_->settings().setValue(u"files.uploadLimit"_s, 512));

        QElapsedTimer clock;
        clock.start();
        QHash<qint64, QList<qint64>> times; // Of each transfer.
        connect(scripting_->sftp(), &SftpApi::eventPublished, this, [&](const QString&, const QVariant& transfer) {
            times[transfer.toMap().value(u"id"_s).toLongLong()] << clock.elapsed();
        });
        const auto untold = qScopeGuard([this] { disconnect(scripting_->sftp(), &SftpApi::eventPublished, this, nullptr); });
        const auto started = evalLua(QStringLiteral(R"lua(
            _G.progressEvents = {}
            muxora.events.on('sftp.progress', function(_, ev)
              _G.progressEvents[#_G.progressEvents + 1] = ev.data
            end)
            return muxora.sftp.upload('box', { %1 }, '/batch')
        )lua")
                                         .arg(luaPaths.join(u", "_s)));
        QVERIFY2(started.ok, qPrintable(started.error));
        const QVariantMap finalTransfer = started.values.value(0).toMap();
        const qint64 transferId = finalTransfer.value(u"id"_s).toLongLong();
        QCOMPARE(finalTransfer.value(u"state"_s).toString(), u"done"_s);

        QVariantList seenForId;
        QVERIFY(QTest::qWaitFor([&] {
            seenForId.clear();
            const auto poll = evalLua(u"return _G.progressEvents"_s);
            for (const QVariant& item : poll.values.value(0).toList()) {
                const QVariantMap map = item.toMap();
                if (map.value(u"id"_s).toLongLong() == transferId)
                    seenForId.append(map);
            }
            return !seenForId.isEmpty() && seenForId.last().toMap().value(u"state"_s).toString() == u"done"_s;
        }));

        QVERIFY2(seenForId.size() >= 2, qPrintable(u"Expected in-flight progress before done, got %1"_s.arg(seenForId.size())));
        QVERIFY(seenForId.first().toMap().value(u"state"_s).toString() != u"done"_s);
        const QVariantMap lastEvent = seenForId.last().toMap();
        QCOMPARE(lastEvent.value(u"state"_s).toString(), u"done"_s);
        QCOMPARE(lastEvent.value(u"files"_s).toInt(), fileCount);
        QCOMPARE(lastEvent.value(u"total_files"_s).toInt(), fileCount);
        QCOMPARE(lastEvent.value(u"bytes"_s).toLongLong(), qint64(fileCount) * eachBytes.size());

        const QList<qint64>& told = times[transferId];
        for (qsizetype i = 10; i < told.size(); ++i)
            QVERIFY2(told[i] - told[i - 10] >= 1000, qPrintable(u"11 events in %1 ms"_s.arg(told[i] - told[i - 10])));

        for (int i = 0; i < fileCount; ++i)
            QCOMPARE(read(u"server/batch/part_%1.dat"_s.arg(i, 2, 10, u'0')), eachBytes);
    }

    void tellsOfTransfersThatTheUserStarts()
    {
        QVERIFY(evalLua(u"muxora.events.on('sftp.progress', function(_, ev) _G.last = ev.data.state end)"_s).ok);
        const auto local = files_->place(LocalPlace::localId);
        files_->transfers().add({.source = local, .target = local, .from = {LocalFiles::path(directory_->filePath(u"here/b.txt"_s))},
                                 .to = LocalFiles::path(directory_->filePath(u"here/sub"_s))});
        QVERIFY(QTest::qWaitFor([&] { return evalLua(u"return _G.last"_s).values.value(0).toString() == u"done"_s; }));
    }

    void keepsSpacesOfNames()
    {
        logIntoServer();
        put(u"server/docs/report"_s, "another");
        put(u"server/docs/%"_s + QString::fromLatin1("report "_ba.toHex()), "this");
        const auto deleted = evalLua(uR"lua(
            for _, file in ipairs(muxora.sftp.list('box', '/docs').files) do
              if file.name:match('^report.') then muxora.sftp.delete('box', '/docs/' .. file.name) end
            end
            return #muxora.sftp.list('box', '/docs', { mask = 'report*' }).files
        )lua"_s);
        QVERIFY2(deleted.ok, qPrintable(deleted.error));
        QCOMPARE(deleted.values.value(0).toInt(), 1);
        QCOMPARE(read(u"server/docs/report"_s), "another");
    }

    void stoppingOrReloadingScriptSuppressesCallbacksWithoutCancellingTransfer()
    {
        logIntoServer();
        const QByteArray payload(512 * 1024, 'M');
        put(u"here/big_stop.bin"_s, payload);
        put(u"here/big_reload.bin"_s, payload);
        const QString localStopFile = directory_->filePath(u"here/big_stop.bin"_s);
        const QString localReloadFile = directory_->filePath(u"here/big_reload.bin"_s);

        // 1. lua.stop cancels the waiting Lua task and suppresses further progress callbacks while the transfer finishes.
        QVERIFY(windows_->settings().setValue(u"files.uploadLimit"_s, 256));
        const auto subscribed = evalLua(uR"lua(
            _G.afterStopCallbacks = 0
            _G.uploadCompletedInLua = false
            muxora.events.on('sftp.progress', function()
              _G.afterStopCallbacks = _G.afterStopCallbacks + 1
            end)
            return true
        )lua"_s);
        QVERIFY2(subscribed.ok, qPrintable(subscribed.error));

        QVERIFY(scripting_->host()->run(
                    QStringLiteral("muxora.sftp.upload('box', %1, '/docs'); _G.uploadCompletedInLua = true")
                        .arg(luaQuote(localStopFile)),
                    u"@stop-test"_s, windows_->context(window_))
                != 0);

        quint64 stopTransferId = 0;
        QVERIFY(QTest::qWaitFor([&] {
            if (scripting_->sftp()->activeCount() != 1)
                return false;
            const auto list = files_->transfers().list();
            if (list.isEmpty())
                return false;
            stopTransferId = list.last().id;
            return list.last().state == TransferQueue::State::Waiting
                   || list.last().state == TransferQueue::State::Running;
        }));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/docs/big_stop.bin"_s)));

        QVERIFY(windows_->execute(u"lua.stop"_s, {}, window_));
        QCOMPARE(scripting_->sftp()->activeCount(), 0);
        QTRY_COMPARE(scripting_->host()->runtime()->suspendedJobs(), 0);
        const int callbacks = evalLua(u"return _G.afterStopCallbacks"_s).values.value(0).toInt();

        // Let the user-visible transfer finish at full speed and verify zero callbacks arrived after lua.stop.
        QVERIFY(windows_->settings().setValue(u"files.uploadLimit"_s, 0));
        QTRY_COMPARE(files_->transfers().status(stopTransferId)->state, TransferQueue::State::Done);
        QCOMPARE(read(u"server/docs/big_stop.bin"_s), payload);
        // Nor when another script follows a transfer.
        const auto other = evalLua(u"return muxora.sftp.upload('local', %1, %2).state"_s.arg(luaQuote(directory_->filePath(u"here/b.txt"_s)), luaQuote(directory_->filePath(u"here/sub"_s))));
        QCOMPARE(other.values.value(0).toString(), u"done"_s);

        const auto checkAfterStop = evalLua(u"return _G.uploadCompletedInLua, _G.afterStopCallbacks"_s);
        QVERIFY2(checkAfterStop.ok, qPrintable(checkAfterStop.error));
        QCOMPARE(checkAfterStop.values.value(0).toBool(), false);
        QCOMPARE(checkAfterStop.values.value(1).toInt(), callbacks);

        // 2. Reloading / unloading cancels active waits and callbacks without cancelling the queued transfer.
        const QString initPath = scripting_->configurationFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(initPath).absolutePath()));
        {
            QSaveFile initFile(initPath);
            QVERIFY(initFile.open(QIODevice::WriteOnly));
            initFile.write("muxora.events.on('sftp.progress', function() error('stale callback after unload') end)\n");
            QVERIFY(initFile.commit());
        }
        QSignalSpy initialized(scripting_.get(), &AppScriptingSetup::initialized);
        QSignalSpy diagnostics(scripting_.get(), &AppScriptingSetup::diagnostic);
        QVERIFY(scripting_->reload());
        QTRY_COMPARE(initialized.size(), 1);
        QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

        QVERIFY(windows_->settings().setValue(u"files.uploadLimit"_s, 256));
        QVERIFY(scripting_->host()->run(
                    QStringLiteral("return muxora.sftp.upload('box', %1, '/docs')").arg(luaQuote(localReloadFile)),
                    u"@reload-test"_s, windows_->context(window_))
                != 0);

        quint64 reloadTransferId = 0;
        QVERIFY(QTest::qWaitFor([&] {
            if (scripting_->sftp()->activeCount() != 1)
                return false;
            const auto list = files_->transfers().list();
            if (list.size() < 2)
                return false;
            reloadTransferId = list.last().id;
            return list.last().state == TransferQueue::State::Waiting
                   || list.last().state == TransferQueue::State::Running;
        }));

        QVERIFY(QFile::remove(initPath));
        QVERIFY(scripting_->reload());
        QCOMPARE(scripting_->sftp()->activeCount(), 0);
        QTRY_COMPARE(initialized.size(), 2);
        QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

        QVERIFY(windows_->settings().setValue(u"files.uploadLimit"_s, 0));
        QTRY_COMPARE(files_->transfers().status(reloadTransferId)->state, TransferQueue::State::Done);
        QCOMPARE(read(u"server/docs/big_reload.bin"_s), payload);
        // What the queue tells next comes after the end of that transfer.
        QSignalSpy told(&files_->transfers(), &TransferQueue::changed);
        const auto local = files_->place(LocalPlace::localId);
        files_->transfers().add({.source = local, .target = local, .from = {LocalFiles::path(directory_->filePath(u"here/b.txt"_s))},
                                 .to = LocalFiles::path(directory_->filePath(u"here"_s)), .whenExists = WhenExists::Skip});
        QTRY_VERIFY(!told.isEmpty());

        QCOMPARE(diagnostics.size(), 0);
        QCOMPARE(scripting_->host()->runtime()->retainedCallbacks(), 0);
        QCOMPARE(scripting_->host()->runtime()->suspendedJobs(), 0);
        QCOMPARE(scripting_->host()->runtime()->memoryBytes(), 0ULL);
    }

private:
    void logIntoServer()
    {
        const auto check = evalLua(u"local ok = pcall(muxora.sftp.list, 'box', '/'); return ok"_s);
        if (check.ok && check.values.value(0).toBool())
            return;
        answerPassword();
        QVERIFY(QTest::qWaitFor([&] {
            const auto res = evalLua(u"local ok = pcall(muxora.sftp.list, 'box', '/'); return ok"_s);
            return res.ok && res.values.value(0).toBool();
        }));
    }

    void answerPassword()
    {
        QQuickWindow* question = nullptr;
        [&] { QTRY_VERIFY((question = dialogNamed(u"SshQuestionDialog"_s)) != nullptr); }();
        QQuickItem* field = itemNamed(question->contentItem(), u"0"_s);
        QVERIFY(field != nullptr);
        field->forceActiveFocus();
        type(question, u"secret"_s);
        clickItem(itemNamed(question->contentItem(), u"DialogAccept"_s));
        [&] { QTRY_VERIFY(dialogNamed(u"SshQuestionDialog"_s) == nullptr); }();
    }

    TabId openFilesTab(const QString& place)
    {
        const TabId tab = windows_->addTab(window_, {u"Files"_s, FilesPage::contentType, FilesPage::stateFor(place, {})});
        const PaneId pane = windows_->model().panes(tab).first();
        [&] { QTRY_VERIFY(workspace_->content(pane) != nullptr); }();
        return tab;
    }

    bool hasRow(TabId tab, const QString& name) const
    {
        QQuickItem* item = workspace_->content(windows_->model().panes(tab).first());
        const auto* page = item ? qobject_cast<const FilesPage*>(item->property("files").value<QObject*>()) : nullptr;
        if (!page)
            return false;
        const FileBrowser& browser = *page->left();
        for (int i = 0; i < browser.rowCount(); ++i) {
            if (browser.data(browser.index(i), FileBrowser::NameRole).toString() == name)
                return true;
        }
        return false;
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

    void put(const QString& name, const QByteArray& content)
    {
        QSaveFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
        QVERIFY(file.commit());
    }

    [[nodiscard]] QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    FilesSetup* files_ = nullptr;
    std::unique_ptr<UserPreferences> preferences_;
    std::unique_ptr<AppScriptingSetup> scripting_;
    WindowId window_;
};

QTEST_MAIN(LuaSftpTest)
#include "lua_sftp_test.moc"
