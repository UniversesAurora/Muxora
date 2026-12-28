// Runs offscreen so clipboard tests use QOffscreenIntegration's private
// clipboard and never touch the user's system clipboard.
#include "script_services.hpp"
#include "scripting_setup.hpp"
#include "common/save_file.hpp"
#include "user_preferences.hpp"
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace window_system;

namespace {

bool writeBytes(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray readBytes(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QString childProgram() {
    return QDir::fromNativeSeparators(
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("muxora-script-child.exe")));
}

void settle() {
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QHash<QString, int> ownedTypes(QObject &first, QObject &second) {
    QSet<QObject *> visited;
    const auto visit = [&](auto &&recurse, QObject *object) -> void {
        if (!object || visited.contains(object))
            return;
        visited.insert(object);
        for (auto *child : object->children())
            recurse(recurse, child);
    };
    visit(visit, &first);
    visit(visit, &second);
    QHash<QString, int> counts;
    for (auto *object : visited)
        ++counts[QString::fromLatin1(object->metaObject()->className())];
    return counts;
}

lua_runtime::ScriptResult evaluate(window_system_lua::ScriptHost *host, const QString &code,
                                   const QString &name = QStringLiteral("@test")) {
    QSignalSpy done(host->runtime(), &lua_runtime::ScriptRuntime::finished);
    const quint64 job = host->run(code, name);
    if (!job)
        return {false, {}, QStringLiteral("failed to enqueue job")};
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 15000) {
        for (const auto &item : done)
            if (item[0].toULongLong() == job)
                return qvariant_cast<lua_runtime::ScriptResult>(item[1]);
        done.wait(25);
    }
    return {false, {}, QStringLiteral("timeout")};
}

bool waitProcessExited(const QString &markerPath, int timeoutMs = 5000) {
    bool ok = false;
    const auto pid = readBytes(markerPath).toULongLong(&ok);
    if (!ok || !pid)
        return false;
#ifdef Q_OS_WIN
    const HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
    if (!handle)
        return true;
    const auto close = qScopeGuard([&] { CloseHandle(handle); });
    return WaitForSingleObject(handle, DWORD(timeoutMs)) == WAIT_OBJECT_0;
#else
    Q_UNUSED(timeoutMs);
    return true;
#endif
}

bool releaseProcessIfRunning(const QString &markerPath, const QString &releasePath) {
    if (!QFileInfo::exists(markerPath))
        return true;
    writeBytes(releasePath, "release");
    return waitProcessExited(markerPath, 5000);
}

struct ParsedHttpRequest {
    QByteArray method;
    QByteArray target;
    QHash<QByteArray, QByteArray> headers;
    QByteArray body;
};

bool tryReadHttpRequest(QTcpSocket *socket, QByteArray &buffer, ParsedHttpRequest &out) {
    buffer.append(socket->readAll());
    const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0)
        return false;
    const QList<QByteArray> lines = buffer.first(headerEnd).split('\n');
    if (lines.isEmpty())
        return false;
    const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
    if (requestLine.size() < 2)
        return false;
    QHash<QByteArray, QByteArray> headers;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon > 0)
            headers.insert(line.first(colon).trimmed().toLower(), line.sliced(colon + 1).trimmed());
    }
    const qint64 contentLength = headers.value("content-length").toLongLong();
    const qsizetype totalNeeded = headerEnd + 4 + qsizetype(contentLength);
    if (buffer.size() < totalNeeded)
        return false;
    out.method = requestLine[0];
    out.target = requestLine[1];
    out.headers = std::move(headers);
    out.body = buffer.sliced(headerEnd + 4, qsizetype(contentLength));
    buffer.remove(0, totalNeeded);
    return true;
}

} // namespace

class ScriptServicesTest final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen")); }

    void storagePersistsPerScriptAcrossReloadAndUnload();
    void storageIsolatesSameNamedScriptsAcrossDirectories();
    void storageRejectsInvalidCallsAndOversizedData_data();
    void storageRejectsInvalidCallsAndOversizedData();
    void clipboardReadsAndWritesPlainTextWithinLimits();
    void fileWatchesReportSettledFileAndDirectoryChanges();
    void fileWatchesEnforceLimitAndCleanUpFailingCallbacks();
    void httpRequestsSupportMethodsHeadersBodiesAndStatuses_data();
    void httpRequestsSupportMethodsHeadersBodiesAndStatuses();
    void httpRequestsRejectInvalidOptionsTimeoutsAndOversizedResponses_data();
    void httpRequestsRejectInvalidOptionsTimeoutsAndOversizedResponses();
    void appRunCapturesExitCodeOutputAndWorkingDirectoryWithoutShell_data();
    void appRunCapturesExitCodeOutputAndWorkingDirectoryWithoutShell();
    void appRunEnforcesValidationTimeoutConcurrencyAndOutputLimits_data();
    void appRunEnforcesValidationTimeoutConcurrencyAndOutputLimits();
    void lifecycleStopReloadAndUnloadReclaimActiveServices();
    void failedInitializationReclaimsRegisteredServices();
};

void ScriptServicesTest::storagePersistsPerScriptAcrossReloadAndUnload() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(writeBytes(dir.filePath("lua/helper.lua"), R"lua(
        local M = {}
        function M.record(v)
          assert(muxora.storage.set('item', v))
          return muxora.storage.get('item'), muxora.storage.keys()
        end
        return M
    )lua"));
    QVERIFY(writeBytes(dir.filePath("lua/pkg/init.lua"), R"lua(
        assert(muxora.storage.set('name', 'package-init'))
        return { stored = muxora.storage.get('name') }
    )lua"));
    QVERIFY(writeBytes(dir.filePath("lua-storage/init.json"), R"({"nullable":null,"emptyList":[]})"));
    QVERIFY(writeBytes(dir.filePath("init.lua"), R"lua(
        local helper = require('helper')
        local pkg = require('pkg')
        assert(pkg.stored == 'package-init')
        local nullSentinel = muxora.storage.get('nullable')
        assert(nullSentinel ~= nil)
        assert(#muxora.storage.get('emptyList') == 0)
        assert(muxora.storage.get('missing') == nil)
        assert(muxora.storage.get('missing', 'fallback') == 'fallback')
        assert(muxora.storage.set('nullable', nullSentinel))
        assert(muxora.storage.set('count', 1))
        assert(muxora.storage.set('count', 2))
        assert(pcall(muxora.storage.set, 'viaPcall', { ok = true, tags = { 'a', 'b' } }))
        assert(muxora.storage.set('temp', 'gone'))
        assert(muxora.storage.remove('temp') == true)
        assert(muxora.storage.remove('temp') == false)
        local item = helper.record('from-helper')
        assert(item == 'from-helper')
        assert(muxora.storage.get('item') == nil)
    )lua"));

    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);
    QVERIFY2(initialized[0][0].toBool(), qPrintable(initialized[0][1].toString()));

    QTRY_VERIFY(QFileInfo::exists(dir.filePath("lua-storage/lua/helper.json")));
    QTRY_VERIFY(QFileInfo::exists(dir.filePath("lua-storage/lua/pkg/init.json")));
    QTRY_COMPARE(QJsonDocument::fromJson(readBytes(dir.filePath("lua-storage/init.json")))
                     .object()
                     .value("count")
                     .toInt(),
                 2);

    // Reloading reads persisted values back into a fresh VM.
    QVERIFY(writeBytes(dir.filePath("init.lua"), R"lua(
        loaded_count = muxora.storage.get('count')
        loaded_pcall = muxora.storage.get('viaPcall').tags[2]
        loaded_keys = table.concat(muxora.storage.keys(), ',')
    )lua"));
    QVERIFY(setup.reload());
    QTRY_COMPARE(initialized.size(), 2);
    QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

    const auto reply = evaluate(setup.host(), "return loaded_count, loaded_pcall, loaded_keys");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values,
             (QVariantList{2, QStringLiteral("b"), QStringLiteral("count,emptyList,nullable,viaPcall")}));

    // Unloading scripts retains all storage files on disk.
    QVERIFY(QFile::remove(dir.filePath("init.lua")));
    QVERIFY(setup.reload());
    QTRY_COMPARE(initialized.size(), 3);
    QVERIFY(initialized.last()[0].toBool());
    QVERIFY(QFileInfo::exists(dir.filePath("lua-storage/init.json")));
    QVERIFY(QFileInfo::exists(dir.filePath("lua-storage/lua/helper.json")));
    QVERIFY(QFileInfo::exists(dir.filePath("lua-storage/lua/pkg/init.json")));
    QCOMPARE(QJsonDocument::fromJson(readBytes(dir.filePath("lua-storage/lua/helper.json")))
                 .object()
                 .value("item")
                 .toString(),
             QStringLiteral("from-helper"));
}

void ScriptServicesTest::storageIsolatesSameNamedScriptsAcrossDirectories() {
    QTemporaryDir dir;
    QTemporaryDir outside;
    QVERIFY(dir.isValid() && outside.isValid());
    const QByteArray module = "local name = ...\nassert(muxora.storage.get('name') == nil)\nassert(muxora.storage.set('name', name))\n";
    for (const QString &path : {dir.filePath("lua/a/deploy.lua"), dir.filePath("lua/b/deploy.lua"), dir.filePath("lua/b/deploy/init.lua"),
                                outside.filePath("deploy.lua")})
        QVERIFY(writeBytes(path, module));
    QVERIFY(writeBytes(dir.filePath("init.lua"),
                       QStringLiteral("require('a.deploy')\nrequire('b.deploy')\nrequire('b.deploy.init')\nassert(loadfile([=[%1]=]))('outside')\n")
                           .arg(outside.filePath("deploy.lua")).toUtf8()));

    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);
    QVERIFY2(initialized[0][0].toBool(), qPrintable(initialized[0][1].toString()));
    const auto stored = [&](const char *file) {
        return QJsonDocument::fromJson(readBytes(dir.filePath(QLatin1String("lua-storage/") + file))).object().value("name").toString();
    };
    QTRY_COMPARE(stored("lua/a/deploy.json"), QStringLiteral("a.deploy"));
    QTRY_COMPARE(stored("lua/b/deploy.json"), QStringLiteral("b.deploy"));
    QTRY_COMPARE(stored("lua/b/deploy/init.json"), QStringLiteral("b.deploy.init"));
}

void ScriptServicesTest::storageRejectsInvalidCallsAndOversizedData_data() {
    QTest::addColumn<QString>("code");
    QTest::newRow("get-empty-key") << QStringLiteral("muxora.storage.get('')");
    QTest::newRow("get-number-key") << QStringLiteral("muxora.storage.get(42)");
    QTest::newRow("set-empty-key") << QStringLiteral("muxora.storage.set('', 1)");
    QTest::newRow("set-nil-value") << QStringLiteral("muxora.storage.set('k', nil)");
    QTest::newRow("remove-non-string") << QStringLiteral("muxora.storage.remove({})");
    QTest::newRow("exceed-10-mib") << QStringLiteral(R"lua(
        local half = string.rep('a', 5 * 1024 * 1024 - 100) -- the names count too
        assert(muxora.storage.set('first', half))
        assert(muxora.storage.set('second', half))
        muxora.storage.set('overflow', string.rep('b', 1024))
    )lua");
}

void ScriptServicesTest::storageRejectsInvalidCallsAndOversizedData() {
    QFETCH(QString, code);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    const auto reply = evaluate(setup.host(), code);
    QVERIFY(!reply.ok);
    if (QString::fromLatin1(QTest::currentDataTag()) == QStringLiteral("exceed-10-mib")) {
        const auto check = evaluate(
            setup.host(),
            "return #muxora.storage.get('first'), #muxora.storage.get('second'), muxora.storage.get('overflow') == nil");
        QVERIFY2(check.ok, qPrintable(check.error));
        QCOMPARE(check.values, (QVariantList{5 * 1024 * 1024 - 100, 5 * 1024 * 1024 - 100, true}));
    } else {
        QVERIFY(!QFileInfo::exists(dir.filePath("lua-storage")));
    }
}

void ScriptServicesTest::clipboardReadsAndWritesPlainTextWithinLimits() {
    QGuiApplication::clipboard()->clear();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    const auto roundTrip = evaluate(setup.host(), R"lua(
        assert(muxora.clipboard.set_text('第一行\nsecond line'))
        assert(not pcall(muxora.clipboard.set_text, 123))
        return muxora.clipboard.text()
    )lua");
    QVERIFY2(roundTrip.ok, qPrintable(roundTrip.error));
    QCOMPARE(roundTrip.values, QVariantList{QStringLiteral("第一行\nsecond line")});
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("第一行\nsecond line"));

    // Verify the byte limit matches the runtime string transfer limit.
    lua_runtime::RuntimeLimits smallLimits;
    smallLimits.maximumStringBytes = 32;
    lua_runtime::ScriptRuntime smallRuntime(smallLimits);
    muxora::AppScriptServices limitedServices(&manager);
    limitedServices.attach(&smallRuntime);
    QVERIFY(!limitedServices.invoke(QStringLiteral("clipboard.set_text"), {QString(33, QLatin1Char('x'))}, {}).ok);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("第一行\nsecond line"));
    QGuiApplication::clipboard()->setText(QString(40, QLatin1Char('y')));
    QVERIFY(!limitedServices.invoke(QStringLiteral("clipboard.text"), {}, {}).ok);
}

void ScriptServicesTest::fileWatchesReportSettledFileAndDirectoryChanges() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString watchedFile = dir.filePath("watched/target.txt");
    const QString siblingFile = dir.filePath("watched/unrelated.txt");
    const QString sentinelFile = dir.filePath("sentinel/done.txt");
    const QString watchedDir = dir.filePath("folder");
    QVERIFY(QDir().mkpath(QFileInfo(watchedFile).path()));
    QVERIFY(QDir().mkpath(QFileInfo(sentinelFile).path()));
    QVERIFY(QDir().mkpath(watchedDir));

    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    const auto install = evaluate(
        setup.host(),
        QStringLiteral(R"lua(
            events = {}
            dir_events = 0
            sentinel_events = 0
            file_watch = muxora.files.watch([=[%1]=], function(ctx, ev)
              events[#events + 1] = { id = ev.id, path = ev.path, exists = ev.exists, win = ctx.window ~= '' }
            end)
            dir_watch = muxora.files.watch([=[%2]=], function(_, ev)
              if ev.exists then dir_events = dir_events + 1 end
            end)
            sentinel_watch = muxora.files.watch([=[%3]=], function()
              sentinel_events = sentinel_events + 1
            end)
            return file_watch
        )lua")
            .arg(QDir::fromNativeSeparators(watchedFile), QDir::fromNativeSeparators(watchedDir),
                 QDir::fromNativeSeparators(sentinelFile)));
    QVERIFY2(install.ok, qPrintable(install.error));
    QCOMPARE(setup.services()->activeWatchCount(), 3);

    // Creating and replacing the watched file fires; sibling changes do not.
    QVERIFY(writeBytes(siblingFile, "unrelated"));
    QVERIFY(writeBytes(sentinelFile, "1"));
    QTRY_COMPARE(evaluate(setup.host(), "return sentinel_events").values.value(0).toInt(), 1);
    QCOMPARE(evaluate(setup.host(), "return #events").values.value(0).toInt(), 0);

    QVERIFY(muxora::saveFile(watchedFile, "v1").isEmpty());
    QTRY_COMPARE(evaluate(setup.host(), "return #events").values.value(0).toInt(), 1);
    const auto firstEvent =
        evaluate(setup.host(), "return events[1].id == file_watch, events[1].exists, events[1].win");
    QVERIFY2(firstEvent.ok, qPrintable(firstEvent.error));
    QCOMPARE(firstEvent.values, (QVariantList{true, true, true}));

    // Atomic replacement via QSaveFile continues to be observed.
    QVERIFY(muxora::saveFile(watchedFile, "version-two").isEmpty());
    QTRY_COMPARE(evaluate(setup.host(), "return #events").values.value(0).toInt(), 2);

    // Directory watch observes a new file inside the directory.
    QVERIFY(writeBytes(QDir(watchedDir).filePath("inside.txt"), "hello"));
    QTRY_VERIFY(evaluate(setup.host(), "return dir_events").values.value(0).toInt() >= 1);

    // Unwatching stops notifications and releases the callback.
    const auto removed = evaluate(
        setup.host(),
        "return muxora.files.unwatch(file_watch), muxora.files.unwatch(file_watch), "
        "muxora.files.unwatch(dir_watch)");
    QVERIFY2(removed.ok, qPrintable(removed.error));
    QCOMPARE(removed.values, (QVariantList{true, false, true}));
    QCOMPARE(setup.services()->activeWatchCount(), 1);
    QTRY_COMPARE(setup.host()->runtime()->retainedCallbacks(), 1);

    QVERIFY(muxora::saveFile(watchedFile, "after-unwatch").isEmpty());
    QVERIFY(writeBytes(sentinelFile, "22"));
    QTRY_COMPARE(evaluate(setup.host(), "return sentinel_events").values.value(0).toInt(), 2);
    QCOMPARE(evaluate(setup.host(), "return #events").values.value(0).toInt(), 2);

    QVERIFY(evaluate(setup.host(), "assert(muxora.files.unwatch(sentinel_watch))").ok);
    QCOMPARE(setup.services()->activeWatchCount(), 0);
    QTRY_COMPARE(setup.host()->runtime()->retainedCallbacks(), 0);
}

void ScriptServicesTest::fileWatchesEnforceLimitAndCleanUpFailingCallbacks() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString triggerPath = dir.filePath("boom.txt");
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    QSignalSpy diagnostics(&setup, &muxora::AppScriptingSetup::diagnostic);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    const auto limitCheck = evaluate(
        setup.host(),
        QStringLiteral(R"lua(
            ids = {}
            for i = 1, 64 do
              ids[i] = muxora.files.watch([=[%1/file_]=] .. i, function() end)
            end
            local ok = pcall(function()
              muxora.files.watch([=[%1/overflow]=], function() end)
            end)
            assert(not ok)
            assert(not pcall(muxora.files.watch, '', function() end))
            for i = 1, 64 do assert(muxora.files.unwatch(ids[i])) end
            muxora.files.watch([=[%2]=], function() error('watch callback failed') end)
            return true
        )lua")
            .arg(QDir::fromNativeSeparators(dir.path()), QDir::fromNativeSeparators(triggerPath)));
    QVERIFY2(limitCheck.ok, qPrintable(limitCheck.error));
    QCOMPARE(setup.services()->activeWatchCount(), 1);
    QTRY_COMPARE(setup.host()->runtime()->retainedCallbacks(), 1);

    QVERIFY(writeBytes(triggerPath, "trigger"));
    QTRY_COMPARE(setup.services()->activeWatchCount(), 0);
    QTRY_COMPARE(setup.host()->runtime()->retainedCallbacks(), 0);
    QVERIFY(!diagnostics.isEmpty());
}

void ScriptServicesTest::httpRequestsSupportMethodsHeadersBodiesAndStatuses_data() {
    QTest::addColumn<QString>("luaCall");
    QTest::addColumn<QByteArray>("expectedMethod");
    QTest::addColumn<QByteArray>("expectedBody");
    QTest::addColumn<int>("serverStatus");
    QTest::addColumn<QByteArray>("serverReason");
    QTest::addColumn<QByteArray>("serverBody");
    QTest::addColumn<bool>("expectedOk");

    QTest::newRow("get-shorthand-200")
        << QStringLiteral("muxora.http.request('%1/items')") << QByteArray("GET") << QByteArray() << 200
        << QByteArray("OK") << QByteArray("{\"hello\":\"世界\"}") << true;
    QTest::newRow("post-json-201")
        << QStringLiteral(
               "muxora.http.request({ method = 'post', url = '%1/create', "
               "headers = { ['Content-Type'] = 'application/json', ['X-Token'] = 'secret' }, "
               "body = '{\"name\":\"muxora\"}' })")
        << QByteArray("POST") << QByteArray("{\"name\":\"muxora\"}") << 201 << QByteArray("Created")
        << QByteArray("created-ok") << true;
    QTest::newRow("not-found-404")
        << QStringLiteral("muxora.http.request({ url = '%1/missing' })") << QByteArray("GET") << QByteArray()
        << 404 << QByteArray("Not Found") << QByteArray("missing-body") << false;
    QTest::newRow("server-error-500")
        << QStringLiteral("muxora.http.request({ method = 'DELETE', url = '%1/fail' })")
        << QByteArray("DELETE") << QByteArray() << 500 << QByteArray("Internal Server Error")
        << QByteArray("failure-detail") << false;
}

void ScriptServicesTest::httpRequestsSupportMethodsHeadersBodiesAndStatuses() {
    QFETCH(QString, luaCall);
    QFETCH(QByteArray, expectedMethod);
    QFETCH(QByteArray, expectedBody);
    QFETCH(int, serverStatus);
    QFETCH(QByteArray, serverReason);
    QFETCH(QByteArray, serverBody);
    QFETCH(bool, expectedOk);

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const QString baseUrl = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());

    ParsedHttpRequest received;
    bool gotRequest = false;
    QTcpSocket *pendingClient = nullptr;
    QByteArray recvBuffer;
    connect(&server, &QTcpServer::newConnection, this, [&] {
        pendingClient = server.nextPendingConnection();
        connect(pendingClient, &QTcpSocket::readyRead, this, [&] {
            if (!gotRequest && tryReadHttpRequest(pendingClient, recvBuffer, received))
                gotRequest = true;
        });
    });

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    QSignalSpy finished(setup.host()->runtime(), &lua_runtime::ScriptRuntime::finished);
    const quint64 job = setup.host()->run(QStringLiteral("return ") + luaCall.arg(baseUrl));
    QVERIFY(job != 0);
    QTRY_VERIFY(gotRequest);
    QCOMPARE(received.method, expectedMethod);
    QCOMPARE(received.body, expectedBody);

    // Other Lua jobs continue to run while this HTTP request awaits its reply.
    const auto concurrent = evaluate(setup.host(), "return 6 * 7");
    QVERIFY2(concurrent.ok, qPrintable(concurrent.error));
    QCOMPARE(concurrent.values, QVariantList{42});

    const QByteArray rawResponse = QByteArray("HTTP/1.1 ") + QByteArray::number(serverStatus) + ' ' +
                                   serverReason + "\r\nContent-Type: text/plain; charset=utf-8\r\n" +
                                   "X-Server: stub\r\nContent-Length: " +
                                   QByteArray::number(serverBody.size()) + "\r\nConnection: close\r\n\r\n" +
                                   serverBody;
    pendingClient->write(rawResponse);
    pendingClient->flush();

    lua_runtime::ScriptResult result;
    QTRY_VERIFY(std::any_of(finished.cbegin(), finished.cend(), [&](const QVariantList &entry) {
        if (entry[0].toULongLong() != job)
            return false;
        result = qvariant_cast<lua_runtime::ScriptResult>(entry[1]);
        return true;
    }));
    QVERIFY2(result.ok, qPrintable(result.error));
    const QVariantMap map = result.values.value(0).toMap();
    QCOMPARE(map.value(QStringLiteral("ok")).toBool(), expectedOk);
    QCOMPARE(map.value(QStringLiteral("status")).toInt(), serverStatus);
    QCOMPARE(map.value(QStringLiteral("body")).toString(), QString::fromUtf8(serverBody));
    QCOMPARE(map.value(QStringLiteral("headers")).toMap().value(QStringLiteral("x-server")).toString(),
             QStringLiteral("stub"));
}

void ScriptServicesTest::httpRequestsRejectInvalidOptionsTimeoutsAndOversizedResponses_data() {
    QTest::addColumn<QString>("mode");
    QTest::newRow("file-scheme") << QStringLiteral("file-scheme");
    QTest::newRow("insecure-option-rejected") << QStringLiteral("insecure-option");
    QTest::newRow("invalid-header-crlf") << QStringLiteral("invalid-header");
    QTest::newRow("invalid-timeout-range") << QStringLiteral("invalid-timeout");
    QTest::newRow("request-timeout") << QStringLiteral("timeout");
    QTest::newRow("content-length-over-16-mib") << QStringLiteral("oversize-header");
    QTest::newRow("streamed-body-over-16-mib") << QStringLiteral("oversize-stream");
    QTest::newRow("concurrency-limit-16") << QStringLiteral("concurrency");
}

void ScriptServicesTest::httpRequestsRejectInvalidOptionsTimeoutsAndOversizedResponses() {
    QFETCH(QString, mode);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const QString url = QStringLiteral("http://127.0.0.1:%1/test").arg(server.serverPort());
    QList<QTcpSocket *> sockets;
    connect(&server, &QTcpServer::newConnection, this, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            sockets.append(socket);
            if (mode == QStringLiteral("oversize-header")) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    socket->readAll();
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 16777217\r\n\r\nx");
                    socket->flush();
                });
            } else if (mode == QStringLiteral("oversize-stream")) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    socket->readAll();
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n");
                    const QByteArray chunk(256 * 1024, 'z');
                    for (int i = 0; i < 65 && socket->state() == QAbstractSocket::ConnectedState; ++i)
                        socket->write(chunk);
                    socket->flush();
                });
            }
        }
    });

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    if (mode == QStringLiteral("concurrency")) {
        for (int i = 0; i < 16; ++i)
            QVERIFY(setup.host()->run(QStringLiteral("return muxora.http.request('%1')").arg(url)) != 0);
        QTRY_COMPARE(setup.services()->pendingHttpCount(), 16);
        const auto overflow = evaluate(setup.host(), QStringLiteral("return muxora.http.request('%1')").arg(url));
        QVERIFY(!overflow.ok);
        setup.services()->stop();
        setup.host()->runtime()->cancelAll();
        QCOMPARE(setup.services()->pendingHttpCount(), 0);
        return;
    }

    QString script;
    if (mode == QStringLiteral("file-scheme"))
        script = QStringLiteral("return muxora.http.request('file:///path/to/local.txt')");
    else if (mode == QStringLiteral("insecure-option"))
        script = QStringLiteral("return muxora.http.request({ url = '%1', insecure = true })").arg(url);
    else if (mode == QStringLiteral("invalid-header"))
        script = QStringLiteral("return muxora.http.request({ url = '%1', headers = { ['X-Test'] = 'a\\r\\nb' } })")
                     .arg(url);
    else if (mode == QStringLiteral("invalid-timeout"))
        script = QStringLiteral("return muxora.http.request({ url = '%1', timeout_ms = 30001 })").arg(url);
    else if (mode == QStringLiteral("timeout"))
        script = QStringLiteral("return muxora.http.request({ url = '%1', timeout_ms = 40 })").arg(url);
    else
        script = QStringLiteral("return muxora.http.request('%1')").arg(url);

    const auto reply = evaluate(setup.host(), script);
    QVERIFY(!reply.ok);
    QCOMPARE(setup.services()->pendingHttpCount(), 0);
}

void ScriptServicesTest::appRunCapturesExitCodeOutputAndWorkingDirectoryWithoutShell_data() {
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<QString>("stdoutText");
    QTest::addColumn<QString>("stderrText");
    QTest::addColumn<bool>("expectedOk");

    QTest::newRow("zero-exit-unicode")
        << 0 << QStringLiteral("标准输出 line") << QStringLiteral("告警 stderr") << true;
    QTest::newRow("nonzero-exit") << 17 << QStringLiteral("partial") << QStringLiteral("failed") << false;
}

void ScriptServicesTest::appRunCapturesExitCodeOutputAndWorkingDirectoryWithoutShell() {
    QFETCH(int, exitCode);
    QFETCH(QString, stdoutText);
    QFETCH(QString, stderrText);
    QFETCH(bool, expectedOk);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString subDir = dir.filePath("工作目录 spaces");
    QVERIFY(QDir().mkpath(subDir));

    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    const QString script =
        QStringLiteral(R"lua(
            local res = muxora.app.run({
              program = [=[%1]=],
              cwd = [=[%2]=],
              args = { '--emit', '%3', [=[%4|]=], [=[%5]=], '--cwd', 'a b & | ; $(echo nope)' },
            })
            return res.ok, res.exit_code, res.stdout, res.stderr
        )lua")
            .arg(childProgram(), QDir::fromNativeSeparators(subDir), QString::number(exitCode), stdoutText,
                 stderrText);

    const auto reply = evaluate(setup.host(), script);
    QVERIFY2(reply.ok, qPrintable(reply.error));
    const QString expectedOut =
        stdoutText + QLatin1Char('|') + QDir::cleanPath(QDir::fromNativeSeparators(subDir)) +
        QStringLiteral("\na b & | ; $(echo nope)");
    QCOMPARE(reply.values, (QVariantList{expectedOk, exitCode, expectedOut, stderrText}));

    // Verify awaiting app.run suspends only its task while other tasks run.
    const QString marker = dir.filePath("run-ready");
    const QString release = dir.filePath("run-release");
    const auto cleanup = qScopeGuard([&] { releaseProcessIfRunning(marker, release); });
    QSignalSpy finished(setup.host()->runtime(), &lua_runtime::ScriptRuntime::finished);
    const quint64 blockedJob = setup.host()->run(
        QStringLiteral("return muxora.app.run([=[%1]=], { '--wait-for-release', [=[%2]=], [=[%3]=] }).exit_code")
            .arg(childProgram(), QDir::fromNativeSeparators(marker), QDir::fromNativeSeparators(release)));
    QVERIFY(blockedJob != 0);
    QTRY_VERIFY(QFileInfo::exists(marker));

    const auto otherTask = evaluate(setup.host(), "return 'unblocked'");
    QVERIFY2(otherTask.ok, qPrintable(otherTask.error));
    QCOMPARE(otherTask.values, QVariantList{QStringLiteral("unblocked")});

    QVERIFY(writeBytes(release, "go"));
    QTRY_VERIFY(std::any_of(finished.cbegin(), finished.cend(), [&](const QVariantList &entry) {
        return entry[0].toULongLong() == blockedJob &&
               qvariant_cast<lua_runtime::ScriptResult>(entry[1]).values == QVariantList{0};
    }));
}

void ScriptServicesTest::appRunEnforcesValidationTimeoutConcurrencyAndOutputLimits_data() {
    QTest::addColumn<QString>("mode");
    QTest::newRow("empty-program") << QStringLiteral("empty-program");
    QTest::newRow("unknown-option-shared-with-launch") << QStringLiteral("unknown-option");
    QTest::newRow("non-string-arg") << QStringLiteral("non-string-arg");
    QTest::newRow("too-many-args") << QStringLiteral("too-many-args");
    QTest::newRow("missing-program") << QStringLiteral("missing-program");
    QTest::newRow("invalid-cwd") << QStringLiteral("invalid-cwd");
    QTest::newRow("timeout-kills-child") << QStringLiteral("timeout");
    QTest::newRow("output-over-16-mib") << QStringLiteral("oversize-output");
    QTest::newRow("concurrency-limit-8") << QStringLiteral("concurrency");
}

void ScriptServicesTest::appRunEnforcesValidationTimeoutConcurrencyAndOutputLimits() {
    QFETCH(QString, mode);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);

    if (mode == QStringLiteral("empty-program")) {
        QVERIFY(!evaluate(setup.host(), "return muxora.app.run({ program = '  ' })").ok);
        QVERIFY(!evaluate(setup.host(), "return muxora.app.launch({ program = '  ' })").ok);
        return;
    }
    if (mode == QStringLiteral("unknown-option")) {
        QVERIFY(!evaluate(setup.host(), "return muxora.app.run({ program = 'x', shell = true })").ok);
        QVERIFY(!evaluate(setup.host(), "return muxora.app.launch({ program = 'x', timeout_ms = 100 })").ok);
        return;
    }
    if (mode == QStringLiteral("non-string-arg")) {
        QVERIFY(!evaluate(setup.host(), "return muxora.app.run('x', { 42 })").ok);
        QVERIFY(!evaluate(setup.host(), "return muxora.app.launch('x', { 42 })").ok);
        return;
    }
    if (mode == QStringLiteral("too-many-args")) {
        const auto reply = evaluate(setup.host(), R"lua(
            local a = {}
            for i = 1, 129 do a[i] = 'x' end
            local ok1 = pcall(muxora.app.run, 'prog', a)
            local ok2 = pcall(muxora.app.launch, 'prog', a)
            return not ok1 and not ok2
        )lua");
        QVERIFY2(reply.ok, qPrintable(reply.error));
        QCOMPARE(reply.values, QVariantList{true});
        return;
    }
    if (mode == QStringLiteral("missing-program") || mode == QStringLiteral("invalid-cwd")) {
        const QString program =
            mode == QStringLiteral("missing-program") ? dir.filePath("no-such-program.exe") : childProgram();
        const QString cwd =
            mode == QStringLiteral("invalid-cwd") ? dir.filePath("no-such-directory") : dir.path();
        // timeout_ms exceeds evaluate()'s wait so hanging until timeout would fail the state checks below.
        const auto reply = evaluate(
            setup.host(),
            QStringLiteral("return muxora.app.run({ program = [=[%1]=], cwd = [=[%2]=], timeout_ms = 30000 })")
                .arg(QDir::fromNativeSeparators(program), QDir::fromNativeSeparators(cwd)));
        QVERIFY(!reply.ok);
        QVERIFY(!reply.error.isEmpty());
        QCOMPARE(setup.services()->runningProcessCount(), 0);
        QCOMPARE(setup.host()->runtime()->suspendedJobs(), 0);
        return;
    }
    if (mode == QStringLiteral("timeout")) {
        const QString marker = dir.filePath("timeout-ready");
        const QString release = dir.filePath("timeout-release");
        const auto cleanup = qScopeGuard([&] { releaseProcessIfRunning(marker, release); });
        const auto reply = evaluate(
            setup.host(),
            QStringLiteral("return muxora.app.run({ program = [=[%1]=], args = { '--wait-for-release', "
                           "[=[%2]=], [=[%3]=] }, timeout_ms = 60 })")
                .arg(childProgram(), QDir::fromNativeSeparators(marker), QDir::fromNativeSeparators(release)));
        QVERIFY(!reply.ok);
        QCOMPARE(setup.services()->runningProcessCount(), 0);
        if (QFileInfo::exists(marker))
            QVERIFY(waitProcessExited(marker, 3000));
        return;
    }
    if (mode == QStringLiteral("oversize-output")) {
        const auto reply = evaluate(
            setup.host(),
            QStringLiteral("return muxora.app.run([=[%1]=], { '--flood', '9000000', '8000000' })")
                .arg(childProgram()));
        QVERIFY(!reply.ok);
        QCOMPARE(setup.services()->runningProcessCount(), 0);
        return;
    }
    if (mode == QStringLiteral("concurrency")) {
        QStringList markers;
        const QString release = dir.filePath("conc-release");
        const auto cleanup = qScopeGuard([&] {
            writeBytes(release, "done");
            for (const auto &m : markers)
                waitProcessExited(m, 3000);
        });
        for (int i = 0; i < 8; ++i) {
            const QString marker = dir.filePath(QStringLiteral("conc-%1").arg(i));
            markers.append(marker);
            QVERIFY(setup.host()->run(
                        QStringLiteral("return muxora.app.run([=[%1]=], { '--wait-for-release', [=[%2]=], [=[%3]=] })")
                            .arg(childProgram(), QDir::fromNativeSeparators(marker),
                                 QDir::fromNativeSeparators(release))) != 0);
        }
        QTRY_COMPARE(setup.services()->runningProcessCount(), 8);
        const auto overflow = evaluate(
            setup.host(),
            QStringLiteral("return muxora.app.run([=[%1]=], { '--emit', '0', '', '' })").arg(childProgram()));
        QVERIFY(!overflow.ok);
        setup.services()->stop();
        setup.host()->runtime()->cancelAll();
        QCOMPARE(setup.services()->runningProcessCount(), 0);
    }
}

void ScriptServicesTest::lifecycleStopReloadAndUnloadReclaimActiveServices() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const QString holdUrl = QStringLiteral("http://127.0.0.1:%1/hold").arg(server.serverPort());
    QList<QPointer<QTcpSocket>> heldSockets;
    connect(&server, &QTcpServer::newConnection, this, [&] {
        while (auto *socket = server.nextPendingConnection())
            heldSockets.append(socket);
    });

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString watchedPath = dir.filePath("watched.txt");
    QStringList allMarkers;
    QStringList allReleases;
    const auto cleanup = qScopeGuard([&] {
        for (qsizetype i = 0; i < allMarkers.size(); ++i)
            releaseProcessIfRunning(allMarkers[i], allReleases[i]);
    });

    WindowManager manager;
    const auto window = manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);
    settle();
    const auto unloadedTypes = ownedTypes(manager, setup);

    QHash<QString, int> steadyTypes;
    for (int generation = 1; generation <= 6; ++generation) {
        const QString marker = dir.filePath(QStringLiteral("gen-%1-ready").arg(generation));
        const QString release = dir.filePath(QStringLiteral("gen-%1-release").arg(generation));
        allMarkers.append(marker);
        allReleases.append(release);

        const QString initSource =
            QStringLiteral(R"lua(
                assert(muxora.storage.set('generation', %1))
                muxora.files.watch([=[%2]=], function() end)
            )lua")
                .arg(QString::number(generation), QDir::fromNativeSeparators(watchedPath));
        QVERIFY(writeBytes(dir.filePath("init.lua"), initSource.toUtf8()));
        QVERIFY(setup.reload());
        QTRY_COMPARE(initialized.size(), generation + 1);
        QVERIFY2(initialized.last()[0].toBool(), qPrintable(initialized.last()[1].toString()));

        if (generation > 1) {
            QVERIFY(waitProcessExited(allMarkers[generation - 2], 3000));
            const auto previousSocket = heldSockets.value(generation - 2);
            QTRY_VERIFY(!previousSocket || previousSocket->state() == QAbstractSocket::UnconnectedState);
        }

        // Start one held HTTP request and one held app.run in this generation.
        QVERIFY(setup.host()->run(QStringLiteral("return muxora.http.request('%1')").arg(holdUrl)) != 0);
        QVERIFY(setup.host()->run(
                    QStringLiteral("return muxora.app.run([=[%1]=], { '--wait-for-release', [=[%2]=], [=[%3]=] })")
                        .arg(childProgram(), QDir::fromNativeSeparators(marker),
                             QDir::fromNativeSeparators(release))) != 0);

        QTRY_COMPARE(setup.services()->activeWatchCount(), 1);
        QTRY_COMPARE(setup.services()->pendingHttpCount(), 1);
        QTRY_COMPARE(setup.services()->runningProcessCount(), 1);
        QTRY_VERIFY(QFileInfo::exists(marker));
        QTRY_COMPARE(heldSockets.size(), generation);
        settle();

        if (generation == 3)
            steadyTypes = ownedTypes(manager, setup);
        else if (generation > 3)
            QCOMPARE(ownedTypes(manager, setup), steadyTypes);
    }

    // Stopping running scripts terminates watches, HTTP requests and app.run.
    QVERIFY(manager.execute(QStringLiteral("lua.stop"), {}, window));
    QCOMPARE(setup.services()->activeWatchCount(), 0);
    QCOMPARE(setup.services()->pendingHttpCount(), 0);
    QCOMPARE(setup.services()->runningProcessCount(), 0);
    QVERIFY(waitProcessExited(allMarkers.last(), 3000));
    QTRY_VERIFY(!heldSockets.last() || heldSockets.last()->state() == QAbstractSocket::UnconnectedState);
    QTRY_COMPARE(setup.host()->runtime()->suspendedJobs(), 0);
    QTRY_COMPARE(setup.host()->runtime()->retainedCallbacks(), 0);

    // The VM remains usable after lua.stop.
    const auto afterStop = evaluate(setup.host(), "return muxora.storage.get('generation')");
    QVERIFY2(afterStop.ok, qPrintable(afterStop.error));
    QCOMPARE(afterStop.values, QVariantList{6});

    // Unloading reclaims VM memory and QObjects while preserving storage files.
    QVERIFY(QFile::remove(dir.filePath("init.lua")));
    QVERIFY(setup.reload());
    QTRY_COMPARE(initialized.size(), 8);
    QVERIFY(initialized.last()[0].toBool());
    settle();

    QCOMPARE(setup.services()->activeWatchCount(), 0);
    QCOMPARE(setup.services()->pendingHttpCount(), 0);
    QCOMPARE(setup.services()->runningProcessCount(), 0);
    QCOMPARE(setup.host()->runtime()->memoryBytes(), 0ULL);
    QCOMPARE(setup.host()->runtime()->retainedCallbacks(), 0);
    QCOMPARE(setup.host()->runtime()->suspendedJobs(), 0);
    QCOMPARE(ownedTypes(manager, setup), unloadedTypes);
    QCOMPARE(QJsonDocument::fromJson(readBytes(dir.filePath("lua-storage/init.json")))
                 .object()
                 .value("generation")
                 .toInt(),
             6);
}

// They would go on in an environment that is gone.
void ScriptServicesTest::failedInitializationReclaimsRegisteredServices() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(writeBytes(dir.filePath("init.lua"),
                       QStringLiteral("muxora.files.watch([=[%1]=], function() end)\nerror('on purpose')\n").arg(dir.path()).toUtf8()));
    WindowManager manager;
    manager.createWindow();
    muxora::UserPreferences prefs(dir.path());
    muxora::AppScriptingSetup setup(&manager, prefs);
    QSignalSpy initialized(&setup, &muxora::AppScriptingSetup::initialized);
    setup.start();
    QTRY_COMPARE(initialized.size(), 1);
    QVERIFY(!initialized[0][0].toBool());
    QVERIFY(!setup.services()->hasActiveOperations());
}

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ScriptServicesTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "script_services_test.moc"
