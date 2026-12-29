// SPDX-License-Identifier: MIT
#include "api_catalog.hpp"
#include <window_system_lua/script_host.hpp>
#include <window_system/window_manager.hpp>
#include "../../window-system/tests/fake_window_presenter.hpp"
#include <lauxlib.h>
#include <QGuiApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <chrono>
#include <algorithm>
#include <memory>

using namespace window_system;
using lua_runtime::ScriptResult;
using window_system_lua::ScriptHost;
namespace {
ScriptResult run(ScriptHost &host, QString source, CommandContext context = {}) {
    QSignalSpy finished(host.runtime(), &lua_runtime::ScriptRuntime::finished);
    const auto job = host.run(std::move(source), "@test", context);
    if (!job)
        return {false, {}, "Host was not initialized"};
    QElapsedTimer clock;
    clock.start();
    // Only a guard against a hang: a script of many host calls takes seconds
    // when other suites keep the processors busy.
    while (clock.elapsed() < 50000) {
        for (const auto &item : finished)
            if (item[0].toULongLong() == job)
                return qvariant_cast<ScriptResult>(item[1]);
        finished.wait(50);
    }
    return {false, {}, "Job timed out"};
}
bool initialize(ScriptHost &host, QString source = {}) {
    QSignalSpy initialized(&host, &ScriptHost::initialized);
    host.initialize(std::move(source));
    if (initialized.isEmpty() && !initialized.wait(10000))
        return false;
    if (!initialized[0][0].toBool())
        qWarning().noquote() << initialized[0][1].toString();
    return initialized[0][0].toBool();
}
TabId addModelTab(WindowManager &manager, WindowId window, QString name = "Editor") {
    return manager.addTab(window, {std::move(name), "test.editor", {}});
}
} // namespace
// Long enough for one with the same timeout that began before.
void waitUntilAnotherIsReleased() {
    WindowManager manager;
    ScriptHost host(&manager);
    host.setIdleTimeout(std::chrono::milliseconds(25));
    QVERIFY(run(host, "return 1").ok);
    QTRY_VERIFY(!host.runtime()->isLoaded());
}

class ScriptHostTest final : public QObject {
    Q_OBJECT
  private slots:
    void runsWithoutInitialization();
    void releasesLuaOnceNothingNeedsIt_data();
    void releasesLuaOnceNothingNeedsIt();
    void suspendedInteractiveServiceKeepsLuaLoadedUntilAnswered();
    void reloadAndUnloadCloseWaitingInteractiveServices_data();
    void reloadAndUnloadCloseWaitingInteractiveServices();
    void keepsWhatAConfigurationHasDefined();
    void releasesLuaAfterAConfigurationWithoutUse_data();
    void releasesLuaAfterAConfigurationWithoutUse();
    void apiCatalogMatchesRegisteredHostHandlers();
    void typeDeclarationsCompileAsLuaChunk();
    void everyFunctionIsInTheCatalog();
    void foldersApiFollowsTheModel();
    void stateAndLiveQueriesUseValuesOnly();
    void sameCommandPrefixBindingsAreAtomicAndRestoreOnUnload_data();
    void sameCommandPrefixBindingsAreAtomicAndRestoreOnUnload();
    void internalShortcutPrefixAliasesAreRejected_data();
    void internalShortcutPrefixAliasesAreRejected();
    void shortcutsUnderAnotherConditionDoNotConflict();
    void exactShortcutAliasesUpdateArgumentsWithoutDuplicates();
    void explicitCommandContextDoesNotFollowLaterFocus();
    void layoutOperationsKeepContentIdentity();
    void stickyTabsAreScriptable();
    void hierarchyConversionsKeepTheSamePaneObjects();
    void customChromeIsReleasedWithItsScriptGeneration();
    void initializationFailureReleasesPartialRegistrations();
    void reloadReplacesFunctionsAndRestoresUnderlyingBindings();
    void eventCallbacksAreBoundedAndCanUnsubscribe();
    void eventCallbacksPreserveOrderAndReleaseQueuedValues();
    void overloadedRuntimeDoesNotStrandEventResources();
    void timersAreCancelledOnUnloadAndOneShotsReleaseCallbacks();
    void standardModulesCanCallTheHostAtTopLevel_data();
    void standardModulesCanCallTheHostAtTopLevel();
    void standardModuleLoadingPreservesLuaSemantics_data();
    void standardModuleLoadingPreservesLuaSemantics();
    void nestedModuleLoadingCanYieldThroughUserCoroutines();
    void cancellingModuleLoadingDoesNotCacheOrContinueTheModule();
    void nonyieldableModuleLoadingHasNoHostSideEffects();
    void standardModulesUseUserPathsAndPackageLoaded();
    void standardModulesReportMissingFilesAndUnavailableCLibraries();
    void osExitUsesTheHostAndDoesNotTerminateAnExternalHost();
    void invalidArgumentsDoNotPartiallyReplaceBindings();
    void scriptEffectsRespectCloseGuard();
    void registrationObserversCanDestroyTheScriptHost();
    void restoreWaitsForClosePermission();
    void layoutSnapshotsPreserveEmptyArrays();
    void appearanceAndComponentBarsUseTypedDescriptions();
    void settingsRejectWrongValuesAndChangeNothing();
    void scriptSettingsRegisterReadUpdateAndSurviveUnload();
    void invalidScriptSettingsAreRejected_data();
    void invalidScriptSettingsAreRejected();
    void componentServicesFollowProviderLifetime();
    void rejectedRegistrationsReleaseFunctionReferences();
    void failingPeriodicCallbacksStopAndReleaseTheirReferences();
};
void ScriptHostTest::runsWithoutInitialization() {
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    host.publishEvent("user.ignored", 1);
    host.unload();
    QVERIFY(!host.runtime()->isLoaded());
    const auto reply = run(host, "return #muxora.windows.list()");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{1});
}
void ScriptHostTest::releasesLuaOnceNothingNeedsIt_data() {
    QTest::addColumn<QString>("needs");
    QTest::addColumn<QString>("ends");
    QTest::newRow("nothing") << QStringLiteral("temporary=42") << QString();
    QTest::newRow("command")
        << QStringLiteral("muxora.commands.register({id='user.idle',title='Idle'},function()end)")
        << QStringLiteral("assert(muxora.commands.remove('user.idle'))");
    QTest::newRow("subscription") << QStringLiteral("sub=muxora.events.on('user.idle',function()end)")
                                  << QStringLiteral("assert(muxora.events.off(sub))");
    QTest::newRow("timer") << QStringLiteral("timer=muxora.timers.every(3600000,function()end)")
                           << QStringLiteral("assert(muxora.timers.cancel(timer))");
}
void ScriptHostTest::releasesLuaOnceNothingNeedsIt() {
    QFETCH(QString, needs);
    QFETCH(QString, ends);
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    host.setIdleTimeout(std::chrono::milliseconds(25));
    auto reply = run(host, needs);
    QVERIFY2(reply.ok, qPrintable(reply.error));
    if (!ends.isEmpty()) {
        waitUntilAnotherIsReleased();
        QVERIFY(host.runtime()->isLoaded());
        reply = run(host, ends);
        QVERIFY2(reply.ok, qPrintable(reply.error));
    }
    QTRY_VERIFY(!host.runtime()->isLoaded());
    reply = run(host, "return temporary==nil, #muxora.windows.list()");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, (QVariantList{true, 1}));
}
void ScriptHostTest::suspendedInteractiveServiceKeepsLuaLoadedUntilAnswered() {
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    host.setIdleTimeout(std::chrono::milliseconds(25));
    quint64 waitingJob = 0;
    QVERIFY(host.registerService("fixture.prompt", [&](QString, QVariantList, QVariantMap) {
        waitingJob = host.runtime()->currentHostJob();
        return ScriptResult::interactive();
    }));
    QSignalSpy finished(host.runtime(), &lua_runtime::ScriptRuntime::finished);
    const auto promptJob = host.run("temporary=19; return muxora.call('fixture.prompt')");
    QVERIFY(promptJob != 0);
    QTRY_VERIFY(waitingJob == promptJob);

    waitUntilAnotherIsReleased();
    QVERIFY(host.runtime()->isLoaded());
    const auto whileWaiting = run(host, "return temporary, #muxora.windows.list()");
    QVERIFY2(whileWaiting.ok, qPrintable(whileWaiting.error));
    QCOMPARE(whileWaiting.values, (QVariantList{19, 1}));

    waitUntilAnotherIsReleased();
    QVERIFY(host.runtime()->isLoaded());
    QVERIFY(host.runtime()->reply(waitingJob, {true, {QStringLiteral("accepted")}, {}}));
    QTRY_VERIFY(std::any_of(finished.cbegin(), finished.cend(), [&](const QVariantList &item) {
        return item.at(0).toULongLong() == promptJob &&
               qvariant_cast<ScriptResult>(item.at(1)).values == QVariantList{QStringLiteral("accepted")};
    }));
    QTRY_VERIFY(!host.runtime()->isLoaded());
}
void ScriptHostTest::reloadAndUnloadCloseWaitingInteractiveServices_data() {
    QTest::addColumn<bool>("reload");
    QTest::newRow("reload") << true;
    QTest::newRow("unload") << false;
}
void ScriptHostTest::reloadAndUnloadCloseWaitingInteractiveServices() {
    QFETCH(bool, reload);
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    QSet<quint64> openPrompts;
    QVERIFY(host.registerService("fixture.prompt", [&](QString, QVariantList, QVariantMap) {
        openPrompts.insert(host.runtime()->currentHostJob());
        return ScriptResult::interactive();
    }));
    connect(host.runtime(), &lua_runtime::ScriptRuntime::hostCallCancelled, &host, [&](quint64 job) {
        openPrompts.remove(job);
    });
    QVERIFY(initialize(host, "generation=1"));
    QSignalSpy finished(host.runtime(), &lua_runtime::ScriptRuntime::finished);
    const auto first = host.run("return muxora.call('fixture.prompt')");
    const auto second = host.run("return muxora.call('fixture.prompt')");
    QVERIFY(first != 0 && second != 0);
    QTRY_COMPARE(openPrompts.size(), 2);

    if (reload) {
        QVERIFY(initialize(host, "generation=2"));
    } else {
        QSignalSpy reset(host.runtime(), &lua_runtime::ScriptRuntime::resetFinished);
        host.unload();
        QTRY_COMPARE(reset.size(), 1);
    }
    QVERIFY(openPrompts.isEmpty());
    QCOMPARE(host.runtime()->suspendedJobs(), 0);
    for (const quint64 job : {first, second}) {
        const auto it = std::find_if(finished.cbegin(), finished.cend(),
                                     [job](const QVariantList &item) { return item.at(0).toULongLong() == job; });
        QVERIFY(it != finished.cend());
        const auto result = qvariant_cast<ScriptResult>(it->at(1));
        QVERIFY(!result.ok);
        QVERIFY2(result.error.contains("cancelled", Qt::CaseInsensitive), qPrintable(result.error));
    }
    if (reload) {
        const auto reply = run(host, "return generation");
        QVERIFY2(reply.ok, qPrintable(reply.error));
        QCOMPARE(reply.values, QVariantList{2});
    } else {
        QCOMPARE(host.runtime()->memoryBytes(), 0ULL);
        QCOMPARE(host.runtime()->retainedCallbacks(), 0);
        for (const auto &count : host.resourceCounts())
            QCOMPARE(count.toLongLong(), 0);
    }
}
// Code that is run later may use what it has defined.
void ScriptHostTest::keepsWhatAConfigurationHasDefined() {
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    host.setIdleTimeout(std::chrono::milliseconds(25));
    QVERIFY(initialize(host, "configured=73"));
    waitUntilAnotherIsReleased();
    const auto reply = run(host, "return configured");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{73});
}
void ScriptHostTest::releasesLuaAfterAConfigurationWithoutUse_data() {
    QTest::addColumn<QString>("source");
    QTest::newRow("empty") << QString();
    QTest::newRow("broken") << QStringLiteral("this is not Lua");
}
void ScriptHostTest::releasesLuaAfterAConfigurationWithoutUse() {
    QFETCH(QString, source);
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    host.setIdleTimeout(std::chrono::milliseconds(25));
    QSignalSpy initialized(&host, &ScriptHost::initialized);
    host.initialize(source, QStringLiteral("@init.lua"));
    QTRY_COMPARE(initialized.size(), 1);
    QCOMPARE(initialized[0][0].toBool(), source.isEmpty());
    QTRY_VERIFY(!host.runtime()->isLoaded());
}
void ScriptHostTest::apiCatalogMatchesRegisteredHostHandlers() {
    WindowManager manager;
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    QSet<QString> catalogHandlers;
    for (const auto &entry : window_system_lua::luaApiCatalog())
        if (entry.hostHandler[0])
            catalogHandlers.insert(QString::fromUtf8(entry.hostHandler));
    const auto registered = window_system_lua::registeredHostHandlers(host);
    const QSet<QString> actualHandlers(registered.cbegin(), registered.cend());
    auto missing = (actualHandlers - catalogHandlers).values();
    auto extra = (catalogHandlers - actualHandlers).values();
    missing.sort();
    extra.sort();
    QCOMPARE(missing, QStringList{});
    QCOMPARE(extra, QStringList{});
}
void ScriptHostTest::typeDeclarationsCompileAsLuaChunk() {
    const auto declarations = window_system_lua::luaTypeDeclarations();
    QVERIFY(declarations.startsWith("---@meta\n"));
    lua_State *state = luaL_newstate();
    QVERIFY(state != nullptr);
    const auto close = qScopeGuard([&] { lua_close(state); });
    const int status = luaL_loadbufferx(state, declarations.constData(),
                                        static_cast<size_t>(declarations.size()), "@muxora.d.lua", "t");
    QVERIFY2(status == LUA_OK, status == LUA_OK ? "" : lua_tostring(state, -1));
}
void ScriptHostTest::everyFunctionIsInTheCatalog() {
    QStringList described;
    for (const auto &function : window_system_lua::luaApiCatalog())
        described.append(QLatin1StringView(function.group) + '.' + QLatin1StringView(function.name));
    WindowManager manager;
    ScriptHost host(&manager);
    const auto reply = run(host, R"lua(
        local names = {}
        local function collect(group, members)
          for name, member in pairs(members) do
            if type(member)=='function' and name:sub(1,1)~='_' then names[#names+1] = group..'.'..name end
          end
        end
        collect('', muxora)
        for name, member in pairs(muxora) do if type(member)=='table' then collect(name, member) end end
        return names
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    auto existing = reply.values.value(0).toStringList();
    // A service may not take the name of one of the groups.
    QVERIFY(!host.registerService("folders.extra", [](QString, QVariantList, QVariantMap) { return ScriptResult{}; }));
    described.sort();
    existing.sort();
    QCOMPARE(existing, described);
}
void ScriptHostTest::foldersApiFollowsTheModel() {
    // Tab folders (tab strip design 12) through the Lua adapter.
    WindowManager manager; const auto window = manager.createWindow();
    const auto a = addModelTab(manager, window, "A"), b = addModelTab(manager, window, "B"), c = addModelTab(manager, window, "C");
    const auto group = manager.model().groupForTab(a);
    const auto id = [](QUuid value) { return value.toString(QUuid::WithoutBraces); };
    ScriptHost host(&manager); QVERIFY(initialize(host));
    auto reply = run(host, QString("return muxora.folders.new({'%1','%2'}, {name='Work', color='blue'})").arg(id(a), id(c)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    const QUuid folder(reply.values[0].toString()); QVERIFY(manager.model().folder(folder));
    QCOMPARE(manager.model().folderTabs(folder), (QVector<TabId>{a, c}));
    reply = run(host, QString("local list = muxora.folders.list('%1'); return #list, list[1].name, list[1].color, list[1].icon, #list[1].tabs").arg(id(group)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toInt(), 1); QCOMPARE(reply.values[1].toString(), QStringLiteral("Work"));
    QCOMPARE(reply.values[2].toString(), QStringLiteral("blue")); QVERIFY(reply.values[3].toString().isEmpty());
    QCOMPARE(reply.values[4].toInt(), 2);
    reply = run(host, QString("return muxora.folders.rename('%1','Logs'), muxora.folders.icon('%1','star'), muxora.folders.collapse('%1', true), muxora.folders.add_tab('%1','%2')")
        .arg(id(folder), id(b)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(reply.values[0].toBool() && reply.values[1].toBool() && reply.values[2].toBool() && reply.values[3].toBool());
    QCOMPARE(manager.model().folder(folder)->name, QStringLiteral("Logs"));
    QCOMPARE(manager.model().folder(folder)->icon, QStringLiteral("star"));
    QVERIFY(manager.model().folder(folder)->collapsed);
    QCOMPARE(manager.model().folderTabs(folder).size(), 3);
    reply = run(host, QString("return muxora.folders.list('%1')[1].icon, muxora.tabs.list('%1')[1].folder").arg(id(group)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toString(), QStringLiteral("star"));
    QCOMPARE(reply.values[1].toString(), id(folder));
    // Unknown colors, icons and folders are refused; nothing changes.
    reply = run(host, QString("return muxora.folders.color('%1','no-such-color'), muxora.folders.icon('%1','no-such-icon')").arg(id(folder)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(!reply.values[0].toBool() && !reply.values[1].toBool());
    QCOMPARE(manager.model().folder(folder)->icon, QStringLiteral("star"));
    reply = run(host, QString("return muxora.folders.icon('%1')").arg(id(folder)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QVERIFY(reply.values[0].toBool());
    QVERIFY(manager.model().folder(folder)->icon.isEmpty());
    reply = run(host, QString("return muxora.folders.rename('%1','x')").arg(id(QUuid::createUuid())));
    QVERIFY(!reply.ok);
    reply = run(host, QString("return muxora.folders.icon('%1','star')").arg(id(QUuid::createUuid())));
    QVERIFY(!reply.ok);
    reply = run(host, QString("return muxora.folders.ungroup('%1')").arg(id(folder)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QVERIFY(reply.values[0].toBool()); QVERIFY(!manager.model().folder(folder));
    QVERIFY(manager.model().validate());
}
void ScriptHostTest::hierarchyConversionsKeepTheSamePaneObjects() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto first = addModelTab(manager, window, "First");
    const auto firstPane = manager.model().tab(first)->activePane;
    const auto second = addModelTab(manager, window, "Second");
    const auto group = manager.model().groupForTab(second);
    ScriptHost host(&manager); QVERIFY(initialize(host));
    auto reply = run(host, QString("return muxora.groups.to_tab('%1')").arg(group.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QCOMPARE(reply.values[0].toString(), second.toString(QUuid::WithoutBraces));
    QCOMPARE(manager.model().panes(second).size(), 2); QCOMPARE(manager.model().tabForPane(firstPane), second);
    reply = run(host, QString("return muxora.tabs.to_group('%1','top')").arg(second.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QCOMPARE(manager.model().group(QUuid(reply.values[0].toString()))->tabs.size(), 2);
    const auto newPane = manager.splitPane(second, manager.model().tab(second)->activePane, Placement::Right);
    reply = run(host, QString("return muxora.panes.to_tab('%1')").arg(newPane.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); const QUuid extracted(reply.values[0].toString()); QVERIFY(!extracted.isNull());
    reply = run(host, QString("return muxora.tabs.into_tab('%1','%2',nil,'bottom')")
        .arg(extracted.toString(QUuid::WithoutBraces), second.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QVERIFY(reply.values[0].toBool()); QCOMPARE(manager.model().tabForPane(newPane), second);
    const auto otherWindow = manager.createWindow(); const auto targetTab = addModelTab(manager, otherWindow, "Target");
    reply = run(host, QString("return muxora.groups.into_tab('%1','%2',nil,'left')")
        .arg(manager.model().groupForTab(second).toString(QUuid::WithoutBraces), targetTab.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error)); QVERIFY(reply.values[0].toBool());
    QCOMPARE(manager.model().tabForPane(firstPane), targetTab); QCOMPARE(manager.model().tabForPane(newPane), targetTab);
    QVERIFY(manager.model().validate());
}
void ScriptHostTest::stateAndLiveQueriesUseValuesOnly() {
    WindowManager manager;
    auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host, "counter=40"));
    auto reply = run(
        host,
        "counter=counter+2; return counter,muxora.context(),muxora.windows.list(),muxora.commands.list()");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toLongLong(), 42);
    QCOMPARE(reply.values[1].toMap().value("tab").toString(), tab.toString(QUuid::WithoutBraces));
    QCOMPARE(reply.values[2].toList().size(), 1);
    QCOMPARE(reply.values[3].toList().size(), manager.commands().commands().size());
    reply = run(
        host, "return muxora.settings.update({['tabs.multiline']=true,['tabs.showNumbers']=true}),muxora.settings.get()");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(manager.tabAppearance().multiline);
    QVERIFY(manager.tabAppearance().showNumbers);
}
void ScriptHostTest::sameCommandPrefixBindingsAreAtomicAndRestoreOnUnload_data() {
    QTest::addColumn<bool>("oldIsShort");
    QTest::addColumn<bool>("replace");
    QTest::newRow("reject-existing-short") << true << false;
    QTest::newRow("reject-existing-long") << false << false;
    QTest::newRow("replace-existing-short") << true << true;
    QTest::newRow("replace-existing-long") << false << true;
}
void ScriptHostTest::sameCommandPrefixBindingsAreAtomicAndRestoreOnUnload() {
    QFETCH(bool, oldIsShort);
    QFETCH(bool, replace);
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    const QString shortKey = "Ctrl+Alt+F9";
    const QString longKey = "Ctrl+Alt+F9, X";
    const QString requested = oldIsShort ? longKey : shortKey;
    const QVector<CommandBinding> original{
        {QKeySequence(oldIsShort ? shortKey : longKey), {{"value", "original"}}},
        {QKeySequence("Ctrl+Alt+F8"), {{"value", "retained"}}}};
    Command command;
    command.id = "fixture.prefix";
    command.title = "Prefix fixture";
    command.bindings = original;
    command.execute = [](const CommandContext &) { return true; };
    QVERIFY(manager.commands().add(std::move(command)));
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, QString(R"lua(
        return muxora.keymap.set({'ctrl+alt+f10','%1'},'fixture.prefix',
                                {replace=%2,args={value='replacement'}})
    )lua")
                                     .arg(requested, replace ? "true" : "false"));
    if (replace) {
        QVERIFY2(reply.ok, qPrintable(reply.error));
        QCOMPARE(reply.values, QVariantList{true});
        const QVector<CommandBinding> expected{original[1],
                                               {QKeySequence("Ctrl+Alt+F10"), {{"value", "replacement"}}, {}, BindingSource::Extension},
                                               {QKeySequence(requested), {{"value", "replacement"}}, {}, BindingSource::Extension}};
        QCOMPARE(manager.commands().bindings("fixture.prefix"), expected);
        QCOMPARE(host.resourceCounts()["bindings"].toInt(), 1);
    } else {
        QVERIFY(!reply.ok);
        QCOMPARE(manager.commands().bindings("fixture.prefix"), original);
        QCOMPARE(host.resourceCounts()["bindings"].toInt(), 0);
    }
    host.unload();
    QCOMPARE(manager.commands().bindings("fixture.prefix"), original);
    QCOMPARE(host.resourceCounts()["bindings"].toInt(), 0);
}
void ScriptHostTest::internalShortcutPrefixAliasesAreRejected_data() {
    QTest::addColumn<bool>("shortFirst");
    QTest::addColumn<bool>("replace");
    QTest::newRow("long-first-default") << false << false;
    QTest::newRow("short-first-replace") << true << true;
}
void ScriptHostTest::internalShortcutPrefixAliasesAreRejected() {
    QFETCH(bool, shortFirst);
    QFETCH(bool, replace);
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    Command target;
    target.id = "fixture.target";
    target.title = "Target";
    target.bindings = {{QKeySequence("Ctrl+Alt+F8"), {}}};
    target.execute = [](const CommandContext &) { return true; };
    const auto targetBindings = target.bindings;
    QVERIFY(manager.commands().add(std::move(target)));
    Command other;
    other.id = "fixture.other";
    other.title = "Other";
    other.bindings = {{QKeySequence("Ctrl+Alt+F10"), {}}};
    other.execute = [](const CommandContext &) { return true; };
    const auto otherBindings = other.bindings;
    QVERIFY(manager.commands().add(std::move(other)));
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    // replace=true would also remove the other command's F10 binding if the
    // descriptor were applied before validating all newly supplied aliases.
    const auto aliases = shortFirst ? "'ctrl+alt+f9','ctrl+alt+f9 x'" : "'ctrl+alt+f9 x','ctrl+alt+f9'";
    const auto reply = run(host, QString(R"lua(
        return muxora.keymap.set({%1,'ctrl+alt+f10'},'fixture.target',{replace=%2})
    )lua")
                                     .arg(aliases, replace ? "true" : "false"));
    QVERIFY(!reply.ok);
    QVERIFY(reply.error.contains("prefix", Qt::CaseInsensitive));
    QCOMPARE(manager.commands().bindings("fixture.target"), targetBindings);
    QCOMPARE(manager.commands().bindings("fixture.other"), otherBindings);
    QCOMPARE(host.resourceCounts()["bindings"].toInt(), 0);
}
void ScriptHostTest::shortcutsUnderAnotherConditionDoNotConflict() {
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
        assert(not muxora.keymap.set('ctrl+alt+f9', 'window.new', {when='a &&'}))
    )lua");
    QVERIFY(!reply.ok);
    const auto set = run(host, R"lua(
        muxora.keymap.set('ctrl+alt+f9', 'window.new', {when="mode=='a'"})
        muxora.keymap.set('ctrl+alt+f9 x', 'window.settings', {when="mode=='b'"})
        return muxora.keymap.set('ctrl+alt+f9', 'window.settings')
    )lua");
    QVERIFY2(set.ok, qPrintable(set.error));
    QCOMPARE(manager.commands().bindings("window.new").last().when, QString("mode == 'a'"));
    QCOMPARE(manager.commands().bindings("window.settings").last().when, QString());
}
void ScriptHostTest::exactShortcutAliasesUpdateArgumentsWithoutDuplicates() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    Command command;
    command.id = "fixture.arguments";
    command.title = "Arguments";
    command.bindings = {{QKeySequence("Ctrl+Alt+F8"), {}}};
    const auto original = command.bindings;
    command.execute = [](const CommandContext &) { return true; };
    QVERIFY(manager.commands().add(std::move(command)));
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
        assert(muxora.keymap.set({'ctrl+alt+f9','ctrl+alt+f9'},'fixture.arguments',{args={value='first'}}))
        return muxora.keymap.set('ctrl+alt+f9','fixture.arguments',{args={value='updated'}})
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    const QVector<CommandBinding> expected{original[0],
                                           {QKeySequence("Ctrl+Alt+F9"), {{"value", "updated"}}, {}, BindingSource::Extension}};
    QCOMPARE(manager.commands().bindings("fixture.arguments"), expected);
    host.unload();
    QCOMPARE(manager.commands().bindings("fixture.arguments"), original);
}
void ScriptHostTest::explicitCommandContextDoesNotFollowLaterFocus() {
    WindowManager manager;
    auto window = manager.createWindow();
    const auto original = addModelTab(manager, window, "Original");
    const auto captured = manager.context(window);
    const auto other = addModelTab(manager, window, "Other");
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto source =
        QString("return muxora.commands.execute('workspace.closeTab',{}, "
                "{window='%1',group='%2',tab='%3',pane='%4'})")
            .arg(window.toString(QUuid::WithoutBraces), captured.group.toString(QUuid::WithoutBraces),
                 original.toString(QUuid::WithoutBraces), captured.pane.toString(QUuid::WithoutBraces));
    const auto reply = run(host, source);
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(reply.values[0].toBool());
    QVERIFY(!manager.model().tab(original));
    QVERIFY(manager.model().tab(other));
}
void ScriptHostTest::layoutOperationsKeepContentIdentity() {
    WindowManager manager;
    auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    const auto pane = manager.model().tab(tab)->activePane;
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    auto reply = run(host, R"(
      local c=muxora.context()
      assert(muxora.tabs.rename(c.tab,'From Lua'))
      assert(muxora.sidebar.move(c.tab,'left',false))
      assert(muxora.sidebar.set_size(c.tab,'left',{width=360,height=220}))
      assert(muxora.sidebar.pin(c.tab,true))
      return muxora.tabs.detach(c.tab,'floating')
    )");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(!reply.values[0].toString().isEmpty());
    QCOMPARE(manager.model().tab(tab)->title, QString("From Lua"));
    QCOMPARE(manager.model().tab(tab)->activePane, pane);
    QCOMPARE(manager.peekSize(tab, Edge::Left), QSize(360, 220));
    QVERIFY(manager.model().validate());
}
void ScriptHostTest::stickyTabsAreScriptable() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window, "First");
    const auto second = addModelTab(manager, window, "Second");
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    auto reply = run(host, R"(
      local c=muxora.context()
      assert(muxora.tabs.sticky())
      local group=muxora.groups.list()[1]
      assert(group.sticky_tabs==1 and group.tabs[1]==c.tab)
      assert(muxora.tabs.sticky(nil,false))
      return muxora.groups.list()[1].sticky_tabs
    )");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toInt(), 0);
    QVERIFY(!manager.isTabSticky(second));
    QVERIFY(manager.moveTabToEdge(second, Edge::Left));
    reply = run(host, QStringLiteral("return muxora.tabs.sticky('%1')").arg(second.toString(QUuid::WithoutBraces)));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(!reply.values[0].toBool());
}
void ScriptHostTest::customChromeIsReleasedWithItsScriptGeneration() {
    WindowManager manager;
    addModelTab(manager, manager.createWindow());
    ScriptHost host(&manager);
    QVERIFY(initialize(host, R"(
      muxora.commands.register({id='user.action',title='My action'},function() end)
      muxora.commands.register({id='user.placed',title='Placed',menu={'Custom'}},function() end)
      assert(muxora.toolbars.register({id='user.tools',title='My tools',commands={'user.action'}}))
      assert(muxora.status.register({id='user.counter',text='42'}))
    )"));
    QVERIFY(manager.commands().find("user.action")->menuPath.isEmpty());
    QCOMPARE(manager.commands().find("user.placed")->menuPath, QStringList{"Custom"});
    QCOMPARE(manager.toolbars().size(), 1);
    QVERIFY(manager.statusItemIds().contains("user.counter"));
    host.unload();
    QVERIFY(manager.toolbars().isEmpty());
    QVERIFY(!manager.statusItemIds().contains("user.counter"));
    QVERIFY(!manager.commands().find("user.action"));
    QVERIFY(!manager.commands().find("user.placed"));
    const auto counts = host.resourceCounts();
    for (const auto &count : counts)
        QCOMPARE(count.toInt(), 0);
}
void ScriptHostTest::initializationFailureReleasesPartialRegistrations() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(!initialize(host, R"(
      muxora.commands.register({id='user.partial',title='Partial'},function() end)
      muxora.status.register({id='user.partial_status',text='Partial'})
      error('intentional initialization failure')
    )"));
    QVERIFY(!manager.commands().find("user.partial"));
    QVERIFY(!manager.statusItemIds().contains("user.partial_status"));
    QVERIFY(!host.ready());
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
    QVERIFY(initialize(host));
    QVERIFY(run(host, "return 2+2").ok);
}
void ScriptHostTest::reloadReplacesFunctionsAndRestoresUnderlyingBindings() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    const auto original = manager.commands().bindings("workspace.closeTab");
    ScriptHost host(&manager);
    for (int generation = 1; generation <= 3; ++generation) {
        const auto source = QString(R"(
          value=%1
          muxora.commands.register({id='user.version',title='Version'},function() value=value+100 end)
          muxora.keymap.set('ctrl+alt+f12','workspace.closeTab')
        )")
                                .arg(generation);
        QVERIFY(initialize(host, source));
        QVERIFY(manager.execute("user.version", {}, window));
        const auto reply = run(host, "return value");
        QVERIFY2(reply.ok, qPrintable(reply.error));
        QCOMPARE(reply.values[0].toInt(), 100 + generation);
        QCOMPARE(manager.commands().bindings("workspace.closeTab").size(), original.size() + 1);
    }
    host.unload();
    QCOMPARE(manager.commands().bindings("workspace.closeTab"), original);
}
void ScriptHostTest::eventCallbacksAreBoundedAndCanUnsubscribe() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QSignalSpy errors(&host, &ScriptHost::scriptError);
    QVERIFY(initialize(host, R"(
      events=0
      token=muxora.events.on('terminal.output',function(ctx,event)
        assert(event.data.text=='ready');events=events+1;muxora.events.off(token)
      end)
    )"));
    for (int i = 0; i < 500; ++i)
        host.publishEvent("terminal.output", QVariantMap{{"text", "ready"}});
    auto reply = run(host, "return events");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toInt(), 1);
    QCOMPARE(host.resourceCounts()["subscriptions"].toInt(), 0);
    // The callback waits for the answer of off(), and others run meanwhile.
    QTRY_COMPARE(host.runtime()->pendingJobs(), 0);
    QCOMPARE(errors.size(), 1);
    QVERIFY(errors.first()[0].toString().contains("backlog limit exceeded"));
    QCOMPARE(host.resourceCounts()["deferred_events"].toInt(), 0);
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
}
void ScriptHostTest::eventCallbacksPreserveOrderAndReleaseQueuedValues() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QSignalSpy errors(&host, &ScriptHost::scriptError);
    QVERIFY(initialize(host, "received={};token=muxora.events.on('terminal.output',function(ctx,event) "
                             "table.insert(received,event.data.index) end)"));
    for (int i = 1; i <= 24; ++i)
        host.publishEvent("terminal.output", QVariantMap{{"index", i}});
    QTRY_VERIFY(host.runtime()->pendingJobs() == 0 && host.resourceCounts()["deferred_events"].toInt() == 0);
    auto reply = run(host, "return received");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVariantList expected;
    for (int i = 1; i <= 24; ++i)
        expected.append(i);
    QCOMPARE(reply.values[0].toList(), expected);
    QCOMPARE(errors.size(), 0);
    QCOMPARE(host.resourceCounts()["event_backlog_bytes"].toULongLong(), 0);
    reply = run(host, "assert(muxora.events.off(token))");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
}
void ScriptHostTest::overloadedRuntimeDoesNotStrandEventResources() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host, "muxora.events.on('terminal.output',function()end)"));
    for (int i = 0; i < host.runtime()->limits().maximumPendingJobs; ++i)
        QVERIFY(host.runtime()->execute("return 1") != 0);
    for (int i = 0; i <= host.runtime()->limits().maximumPendingJobs; ++i)
        host.runtime()->invoke({});
    QCOMPARE(host.runtime()->pendingJobs(), host.runtime()->limits().maximumPendingJobs);
    QCOMPARE(host.runtime()->pendingRejections(), host.runtime()->limits().maximumPendingJobs);
    QSignalSpy errors(&host, &ScriptHost::scriptError);
    host.publishEvent("terminal.output", "ready");
    QCOMPARE(host.resourceCounts()["subscriptions"].toInt(), 0);
    QCOMPARE(errors.size(), 1);
    QVERIFY(errors.first()[0].toString().contains("overloaded"));
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
    QCOMPARE(host.resourceCounts()["deferred_events"].toInt(), 0);
    QTRY_COMPARE(host.runtime()->pendingRejections(), 0);
}
void ScriptHostTest::timersAreCancelledOnUnloadAndOneShotsReleaseCallbacks() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host, R"(
      ticks=0
      token=muxora.timers.every(10,function() ticks=ticks+1 end)
    )"));
    QTRY_VERIFY(run(host, "return ticks").values.value(0).toInt() > 1);
    auto reply = run(host, "assert(muxora.timers.cancel(token))");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(host.resourceCounts()["timers"].toInt(), 0);
    host.unload();
    QCOMPARE(host.resourceCounts()["timers"].toInt(), 0);
    QVERIFY(initialize(host, R"(fired=false;muxora.timers.after(10,function()fired=true end))"));
    QTRY_COMPARE(host.resourceCounts()["timers"].toInt(), 0);
    reply = run(host, "return fired");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(reply.values[0].toBool());
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
}
void ScriptHostTest::standardModulesCanCallTheHostAtTopLevel_data() {
    QTest::addColumn<bool>("duringInitialization");
    QTest::newRow("initialization") << true;
    QTest::newRow("ordinary-task") << false;
}
void ScriptHostTest::standardModulesCanCallTheHostAtTopLevel() {
    QFETCH(bool, duringInitialization);
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window, "Before loading");
    ScriptHost host(&manager);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile module(directory.filePath("host_module.lua"));
    QVERIFY(module.open(QIODevice::WriteOnly));
    const QByteArray source = R"lua(
      moduleLoads=(moduleLoads or 0)+1
      assert(muxora.tabs.rename(nil,'Loaded from module'))
      return {tab=muxora.context().tab}
    )lua";
    QCOMPARE(module.write(source), source.size());
    module.close();
    host.setModuleDirectory(directory.path());
    const QString load = QStringLiteral(R"lua(
      local value=require('host_module')
      assert(value.tab==muxora.context().tab)
      assert(value==require('host_module') and moduleLoads==1)
    )lua");
    if (duringInitialization) {
        QVERIFY(initialize(host, load));
    } else {
        QVERIFY(initialize(host));
        const auto reply = run(host, load);
        QVERIFY2(reply.ok, qPrintable(reply.error));
    }
    QCOMPARE(manager.model().tab(tab)->title, QStringLiteral("Loaded from module"));
}
void ScriptHostTest::standardModuleLoadingPreservesLuaSemantics_data() {
    QTest::addColumn<QString>("source");
    QTest::newRow("preload-arguments-and-cache-results") << QStringLiteral(R"lua(
      local loads=0
      package.preload.fixture=function(name,data)
        assert(name=='fixture' and data==':preload:')
        loads=loads+1
        return {value=42},'discarded'
      end
      local first=table.pack(require('fixture'))
      assert(first.n==2 and first[1].value==42 and first[2]==':preload:')
      local cached=table.pack(require('fixture'))
      assert(cached.n==1 and cached[1]==first[1] and loads==1)
    )lua");
    QTest::newRow("custom-searcher-and-loader-data") << QStringLiteral(R"lua(
      local data={source='custom'}
      table.insert(package.searchers,1,function(name)
        assert(name=='fixture')
        assert(muxora.context().window~='')
        return function(module,extra)
          assert(module==name and extra==data)
          return {value=73}
        end,data
      end)
      local value,extra=require('fixture')
      assert(value.value==73 and extra==data and package.loaded.fixture==value)
    )lua");
    QTest::newRow("nil-loader-result-and-nil-loader-data") << QStringLiteral(R"lua(
      local loads=0
      package.searchers={function()
        return function() loads=loads+1 end
      end}
      local first=table.pack(require('fixture'))
      assert(first.n==2 and first[1]==true and first[2]==nil)
      local cached=table.pack(require('fixture'))
      assert(cached.n==1 and cached[1]==true and loads==1)
    )lua");
    QTest::newRow("explicit-loaded-value-with-nil-result") << QStringLiteral(R"lua(
      local value={value=91}
      package.preload.fixture=function(name) package.loaded[name]=value end
      assert(require('fixture')==value and require('fixture')==value)
      package.loaded.fixture=nil
      package.preload.fixture=function(name) package.loaded[name]=false end
      assert(require('fixture')==false and package.loaded.fixture==false)
    )lua");
    QTest::newRow("returned-false-overrides-cache-and-reloads") << QStringLiteral(R"lua(
      local loads=0
      package.preload.fixture=function(name)
        loads=loads+1
        package.loaded[name]={discarded=true}
        return false,'ignored'
      end
      assert(require('fixture')==false and require('fixture')==false)
      assert(loads==2 and package.loaded.fixture==false)
    )lua");
    QTest::newRow("missing-module-messages") << QStringLiteral(R"lua(
      package.searchers={
        function() return 'first' end,
        function() return nil,'ignored' end,
        function() return 42 end,
        function() return false end,
        function() return 'last' end
      }
      expectError(function()require('missing')end,
        "module 'missing' not found:\n\tfirst\n\t42\n\tlast")
    )lua");
    QTest::newRow("failed-loader-can-be-retried") << QStringLiteral(R"lua(
      local loads=0
      package.preload.fixture=function()
        loads=loads+1
        if loads==1 then error('loader failure',0) end
        return 81
      end
      expectError(function()require('fixture')end,'loader failure')
      assert(package.loaded.fixture==nil and require('fixture')==81 and loads==2)
    )lua");
    QTest::newRow("recursive-loading-is-not-rejected") << QStringLiteral(R"lua(
      local loads=0
      package.preload.fixture=function(name)
        loads=loads+1
        if loads<3 then return require(name) end
        return {depth=loads}
      end
      local value=require('fixture')
      assert(value.depth==3 and loads==3 and require('fixture')==value)
    )lua");
    QTest::newRow("numeric-module-name") << QStringLiteral(R"lua(
      package.preload['73']=function(name,data)
        assert(name=='73' and data==':preload:')
        return 74
      end
      assert(require(73)==74 and package.loaded['73']==74)
      expectError(function()require(false)end,
        "bad argument #1 to 'require' (string expected, got boolean)")
    )lua");
}
void ScriptHostTest::standardModuleLoadingPreservesLuaSemantics() {
    QFETCH(QString, source);
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, QStringLiteral(R"lua(
      local function expectError(action,expected)
        local ok,message=pcall(action)
        assert(not ok and type(message)=='string')
        assert(message:sub(-#expected)==expected,message)
      end
    )lua") + source + QStringLiteral("\nreturn true"));
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{true});
}
void ScriptHostTest::nestedModuleLoadingCanYieldThroughUserCoroutines() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    ScriptHost host(&manager);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto write = [&directory](const QString &name, const QByteArray &source) {
        QFile file(directory.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(source) == source.size();
    };
    QVERIFY(write("outer.lua", R"lua(
      local inner=require('inner')
      assert(muxora.tabs.rename(nil,'Nested module'))
      return {tab=muxora.context().tab,inner=inner}
    )lua"));
    QVERIFY(write("inner.lua", R"lua(
      return coroutine.wrap(function()return muxora.context().tab end)()
    )lua"));
    host.setModuleDirectory(directory.path());
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
      local outer=coroutine.create(function()
        return coroutine.wrap(function()
          local ok,value=pcall(require,'outer')
          assert(ok,value)
          assert(value.tab==value.inner)
          return value.tab
        end)()
      end)
      local ok,value=coroutine.resume(outer)
      assert(ok,value)
      assert(coroutine.status(outer)=='dead')
      return value
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{tab.toString(QUuid::WithoutBraces)});
    QCOMPARE(manager.model().tab(tab)->title, QStringLiteral("Nested module"));
}
void ScriptHostTest::cancellingModuleLoadingDoesNotCacheOrContinueTheModule() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window, "Unchanged");
    ScriptHost host(&manager);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile module(directory.filePath("cancelled_module.lua"));
    QVERIFY(module.open(QIODevice::WriteOnly));
    const QByteArray source = R"lua(
      muxora.call('fixture.cancel')
      muxora.tabs.rename(nil,'Must not execute')
      return {loaded=true}
    )lua";
    QCOMPARE(module.write(source), source.size());
    module.close();
    int calls = 0;
    host.setServiceHandler([&](QString method, QVariantList, QVariantMap) {
        if (method != "fixture.cancel")
            return ScriptResult{false, {}, "Unexpected host call"};
        ++calls;
        host.runtime()->cancelAll();
        return ScriptResult{true, {true}, {}};
    });
    host.setModuleDirectory(directory.path());
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
      pcall(require,'cancelled_module')
      muxora.tabs.rename(nil,'Must not continue')
    )lua");
    QVERIFY(!reply.ok);
    QVERIFY2(reply.error.contains("cancel", Qt::CaseInsensitive), qPrintable(reply.error));
    QCOMPARE(calls, 1);
    QCOMPARE(manager.model().tab(tab)->title, QStringLiteral("Unchanged"));
    const auto recovered = run(host, R"lua(
      assert(package.loaded.cancelled_module==nil)
      return muxora.context().tab
    )lua");
    QVERIFY2(recovered.ok, qPrintable(recovered.error));
    QCOMPARE(recovered.values, QVariantList{tab.toString(QUuid::WithoutBraces)});
}
void ScriptHostTest::nonyieldableModuleLoadingHasNoHostSideEffects() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile module(directory.filePath("effect.lua"));
    QVERIFY(module.open(QIODevice::WriteOnly));
    const QByteArray moduleSource = "return muxora.call('fixture.effect')";
    QCOMPARE(module.write(moduleSource), moduleSource.size());
    module.close();
    int calls = 0;
    host.setServiceHandler([&](QString method, QVariantList, QVariantMap) {
        if (method != "fixture.effect")
            return ScriptResult{false, {}, "Unexpected host call"};
        ++calls;
        return ScriptResult{true, {QStringLiteral("loaded")}, {}};
    });
    host.setModuleDirectory(directory.path());
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
      local ok,message=pcall(function()
        table.sort({2,1},function()require('effect');return false end)
      end)
      assert(not ok and message:find('yieldable Lua task',1,true),message)
      assert(package.loaded.effect==nil)
      return true
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{true});
    QCOMPARE(calls, 0);
    const auto recovered = run(host, "return require('effect')");
    QVERIFY2(recovered.ok, qPrintable(recovered.error));
    QCOMPARE(recovered.values[0].toString(), QStringLiteral("loaded"));
    QCOMPARE(calls, 1);
}
void ScriptHostTest::standardModulesUseUserPathsAndPackageLoaded() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir(root.path()).mkpath("a"));
    QVERIFY(QDir(root.path()).mkpath("folder"));
    const auto write = [&root](const QString &name, const QByteArray &source) {
        QFile file(root.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(source) == source.size();
    };
    // The file searcher takes what Lua takes: any size, any bytes, compiled chunks.
    QVERIFY(write("large.lua", "--" + QByteArray(1024 * 1024 + 1, 'x') + "\nreturn 73"));
    QVERIFY(write("bytes.lua", "return '\xff'"));
    QVERIFY(write("a.lua", "loaded=(loaded or 0)+1;return {value=42}"));
    QVERIFY(write("a/b.lua", "return {nested=71}"));
    QVERIFY(write("folder/init.lua", "return {directory=93}"));
    QVERIFY(write("empty.lua", "emptyLoads=(emptyLoads or 0)+1"));
    QVERIFY(write("false_value.lua", "falseLoads=(falseLoads or 0)+1;return false"));
    host.setModuleDirectory(root.path());
    QVERIFY(initialize(host));
    auto reply = run(host, R"lua(
      local first,filename=require('a')
      assert(filename:sub(-6)=='/a.lua')
      assert(first==require('a') and package.loaded.a==first and loaded==1)
      assert(require('a.b').nested==71 and require('folder').directory==93)
      assert(require('empty')==true and require('empty')==true and emptyLoads==1)
      assert(require('false_value')==false and require('false_value')==false and falseLoads==2)
      assert(require('large')==73 and require('bytes'):byte()==255)
      local binary=assert(io.open((filename:gsub('a%.lua$','binary.lua')),'wb'))
      binary:write(string.dump(function() return 42 end)); binary:close()
      assert(require('binary')==42)
      package.loaded.a={value=52}
      assert(require('a').value==52)
      package.loaded.a=nil
      assert(require('a').value==42 and loaded==2)
      return package.path
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    const auto prefix = root.path() + "/?.lua;" + root.path() + "/?/init.lua;";
    QVERIFY(reply.values[0].toString().startsWith(prefix));
    QVERIFY(reply.values[0].toString().size() > prefix.size());
    QVERIFY(initialize(host));
    reply = run(host, "assert(package.loaded.a==nil);return require('a').value,loaded");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, (QVariantList{qlonglong(42), qlonglong(1)}));
}
void ScriptHostTest::standardModulesReportMissingFilesAndUnavailableCLibraries() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, R"lua(
      assert(package.cpath=='')
      local ok,message=pcall(require,'muxora_fixture_does_not_exist')
      assert(not ok and message:find("module 'muxora_fixture_does_not_exist' not found",1,true))
      assert(message:find('no file',1,true))
      local module,problem=package.loadlib('muxora_fixture_missing.dll','luaopen_fixture')
      assert(module==nil and type(problem)=='string' and #problem>0)
      return true
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{true});
}
void ScriptHostTest::osExitUsesTheHostAndDoesNotTerminateAnExternalHost() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    auto reply = run(host, R"lua(
      local ok,message=pcall(os.exit,17,true)
      assert(not ok and message:find('Unknown Lua host method: app.exit',1,true))
      return muxora.context().tab
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, QVariantList{tab.toString(QUuid::WithoutBraces)});
    int calls = 0;
    host.setServiceHandler([&](QString method, QVariantList args, QVariantMap) {
        if (method != "app.exit" || !args.isEmpty())
            return ScriptResult{false, {}, "Unexpected host call"};
        ++calls;
        return ScriptResult{true, {false}, {}};
    });
    reply = run(host, "assert(os.exit(3,true)==false);assert(muxora.app.exit()==false)");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(calls, 2);
    QVERIFY(manager.model().window(window));
    QVERIFY(manager.model().tab(tab));
}
void ScriptHostTest::invalidArgumentsDoNotPartiallyReplaceBindings() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto original = manager.commands().bindings("workspace.closeTab");
    auto reply = run(host, "return muxora.keymap.set({'ctrl+w','Ctrl'},'window.close',{replace=true})");
    QVERIFY(!reply.ok);
    QCOMPARE(manager.commands().bindings("workspace.closeTab"), original);
    reply = run(host, "return muxora.windows.set_visibility(nil,{tabs='yes'})");
    QVERIFY(!reply.ok);
    QVERIFY(manager.tabBarsVisible(window));
}
void ScriptHostTest::scriptEffectsRespectCloseGuard() {
    WindowManager manager;
    auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    manager.setCloseGuard([](const QVector<TabId> &) { return false; });
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, "return muxora.tabs.close(),muxora.windows.close()");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values, (QVariantList{false, false}));
    QVERIFY(manager.model().tab(tab));
}
void ScriptHostTest::registrationObserversCanDestroyTheScriptHost() {
    WindowManager manager;
    auto window = manager.createWindow();
    addModelTab(manager, window);
    auto host = std::make_unique<ScriptHost>(&manager);
    QPointer<ScriptHost> observed(host.get());
    QVERIFY(initialize(*host));
    connect(&manager, &WindowManager::commandsChanged, &manager, [&] {
        if (manager.commands().find("user.destroy"))
            host.reset();
    });
    host->run("muxora.commands.register({id='user.destroy',title='Destroy'},function()end)");
    QTRY_VERIFY(!observed);
    QVERIFY(!manager.commands().find("user.destroy"));
    QVERIFY(manager.model().validate());
}
void ScriptHostTest::restoreWaitsForClosePermission() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    QVERIFY(run(host, "saved = muxora.layout.snapshot()").ok);
    const auto extra = manager.splitPane(tab, manager.model().tab(tab)->activePane, Placement::Right);
    QVERIFY(!extra.isNull());
    WindowManager::PendingClose pending;
    bool approved = false;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        pending = manager.pendingClose();
        return approved;
    });
    const auto before = manager.saveLayout();
    const auto reply = run(host, "return muxora.layout.restore(saved)");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values.size(), 1);
    QVERIFY(!reply.values.first().toBool());
    QCOMPARE(manager.saveLayout(), before);
    QCOMPARE(pending.panes, QVector<PaneId>{extra});
    QVERIFY(pending.repeat);
    const auto retry = pending.repeat;
    approved = true;
    const auto other = manager.addTab(window, {"Other", "test", {}});
    retry();
    QVERIFY(manager.model().tab(other));
    QVERIFY(manager.model().panes(tab).contains(extra));
    approved = false;
    QVERIFY(run(host, "return muxora.layout.restore(saved)").ok);
    const auto accept = pending.repeat;
    QVERIFY(accept);
    approved = true;
    accept();
    QVERIFY(!manager.model().tab(other));
    QCOMPARE(manager.model().panes(tab).size(), 1);
}
void ScriptHostTest::layoutSnapshotsPreserveEmptyArrays() {
    WindowManager manager;
    FakeWindowPresenter presenter;
    manager.setPresenter(&presenter);
    const auto window = manager.createWindow();
    const auto tab = addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto before = manager.model().toJson();
    const auto reply = run(host, "local saved=muxora.layout.snapshot();return muxora.layout.restore(saved)");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(reply.values[0].toBool());
    QCOMPARE(manager.model().toJson(), before);
    QVERIFY(manager.model().tab(tab));
}
void ScriptHostTest::appearanceAndComponentBarsUseTypedDescriptions() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, R"(
      local c=muxora.context()
      assert(muxora.tabs.set_bar(c.tab,'top',{text='Tab status'}))
      assert(muxora.panes.set_bar(c.pane,'bottom','Pane status'))
      assert(muxora.tabs.set_bar_sharing(c.tab,'bottom',false))
      local appearance=muxora.tabs.appearance()
      appearance.colors[1].group_active.background='#fefefe'
      assert(muxora.tabs.set_appearance(appearance))
      assert(muxora.theme.update({name='Lua theme',metrics={spacing=3},accent='#663399'}))
      assert(muxora.settings.update({['window.newTabPosition']='end',['window.dragOutsideKind']='workbench'}))
      return muxora.theme.get().name,muxora.tabs.appearance().colors[1].group_active.background
    )");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toString(), QString("Lua theme"));
    QCOMPARE(QColor(reply.values[1].toString()), QColor("#fefefe"));
    QCOMPARE(manager.theme().metrics.spacing, 3);
    QCOMPARE(manager.behavior().newTabPosition, NewTabPosition::End);
    QCOMPARE(manager.behavior().dragOutsideKind, WindowKind::Workbench);
}
void ScriptHostTest::settingsRejectWrongValuesAndChangeNothing() {
    WindowManager manager;
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    const auto reply = run(host, R"(
      local function check(cases, read, write, sentinel, sentinelDefault)
        for _,case in ipairs(cases) do
          local name,good,bad=table.unpack(case)
          for _,value in ipairs(good) do
            local before=read()
            assert(write({[name]=value}),name)
            for other,kept in pairs(before) do
              assert(other==name or type(kept)=='table' or read()[other]==kept,name..' changed '..other)
            end
            local now=read()[name]
            if type(value)=='table' then
              assert(type(now)=='table' and #now==#value,name)
              for i,item in ipairs(value) do assert(now[i]==item,name) end
            else
              assert(now==value,name)
              if read==muxora.settings.get then assert(muxora.settings.get(name)==value,name) end
            end
          end
          for _,value in ipairs(bad) do
            assert(not pcall(write,{[name]=value,[sentinel]=not sentinelDefault}),name..' took '..tostring(value))
            assert(read()[sentinel]==sentinelDefault,name)
          end
        end
      end
      check({
        {'tabs.clipSidebarTitles',{true,false},{'true',1}},
        {'tabs.maximumSidebarTitleWidth',{0,1000000,113},{-1,1000001,160.5,'160',false,math.huge,0/0}},
        {'tabs.minimumTabWidth',{40,400,150},{39,401,120.5,'120',false,math.huge,0/0}},
        {'tabs.maximumStickyTabWidth',{40,400,260},{39,401,200.5,'200',false,math.huge,0/0}},
        {'tabs.rowExpansion',{'overlay','push'},{'unfold',1}},
        {'tabs.verticalTabWidth',{210,400,280},{209,401,240.5,'280'}},
        {'tabs.stickyTabsOnSeparateRow',{true},{'false',0}},
        {'tabs.preventStickyClose',{'keyboard','mouse','never','keyboardAndMouse'},{'keyboard_and_mouse','always',false}},
        {'window.inputMethodScope',{'application','window','floatingWindow','tabGroup','tab','pane'},{'bad','Tab',false,4,{}}},
        {'window.buttonStyle',{'windows','macos'},{'mac',1}},
        {'keyboard.commandsToSkipContent',{{},{'user.extra','-window.new'}},{'user.extra',false,{1},{a='b'}}},
      }, muxora.settings.get, muxora.settings.update, 'tabs.multiline', false)
      assert(not pcall(muxora.settings.get, 'no.such.setting'))
      assert(not pcall(muxora.settings.update, {['no.such.setting']=true}))

      check({
        {'clip_sidebar_titles',{true,false},{'true',1}},
        {'maximum_sidebar_title_width',{0,1000000,113},{-1,1000001,160.5,'160',false,math.huge,0/0}},
        {'minimum_tab_width',{40,400,150},{39,401,120.5,'120',false,math.huge,0/0}},
        {'maximum_sticky_tab_width',{40,400,260},{39,401,200.5,'200',false,math.huge,0/0}},
        {'row_expansion',{'overlay','push'},{'unfold',1}},
        {'vertical_tab_width',{210,400,280},{209,401,240.5,'280'}},
        {'sticky_tabs_on_separate_row',{true},{'false',0}},
        {'prevent_sticky_close',{'keyboard','mouse','never','keyboard_and_mouse'},{'keyboardAndMouse','always',false}},
      }, muxora.tabs.appearance, muxora.tabs.set_appearance, 'multiline', false)

      -- Whatever can be read can be written back.
      assert(muxora.settings.update(muxora.settings.get()))
      assert(muxora.tabs.set_appearance(muxora.tabs.appearance()))
    )");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(manager.tabAppearance().minimumTabWidth, 150);
    QCOMPARE(manager.tabAppearance().maximumStickyTabWidth, 260);
    QCOMPARE(manager.tabAppearance().verticalTabWidth, 280);
    QCOMPARE(manager.tabAppearance().maximumSidebarTitleWidth, 113);
    QCOMPARE(manager.behavior().inputMethodScope, InputMethodScope::Pane);
    QCOMPARE(manager.behavior().windowButtonStyle, WindowButtonStyle::MacOS);
    QVERIFY(manager.commandsToSkipContent().contains(QStringLiteral("user.extra")));
    QVERIFY(!manager.commandsToSkipContent().contains(QStringLiteral("window.new")));
}
void ScriptHostTest::scriptSettingsRegisterReadUpdateAndSurviveUnload() {
    QTemporaryDir modules;
    QVERIFY(modules.isValid());
    {
        QFile helper(modules.filePath(QStringLiteral("helper.lua")));
        QVERIFY(helper.open(QIODevice::WriteOnly));
        helper.write("assert(muxora.settings.register({id='helper.mode',type='string',enum={'fast','safe'},default='fast'}))\nreturn true\n");
    }
    WindowManager manager;
    manager.settings().load({{QStringLiteral("user.preloaded"), QStringLiteral("from-file")}});
    ScriptHost host(&manager);
    host.setModuleDirectory(modules.path());
    const QString script = R"lua(
        require('helper')
        assert(muxora.settings.register({id='user.preloaded',type='string',default='usual',title='Preloaded'}))
        assert(muxora.settings.register({id='user.flag',type='boolean',default=false,description='Unchanged default'}))
        assert(muxora.settings.register({id='user.port',type='integer',default=22,minimum=1,maximum=65535}))
        assert(muxora.settings.register({id='user.scale',type='number',default=1.25,minimum=0.5,maximum=4.0}))
        assert(muxora.settings.register({id='plugin.hosts',type='stringList',default={}}))
    )lua";
    QSignalSpy initialized(&host, &ScriptHost::initialized);
    host.initialize(script, QStringLiteral("@scripts/plugin.lua"));
    QVERIFY(initialized.wait(10000) || !initialized.isEmpty());
    QVERIFY2(initialized.first()[0].toBool(), qPrintable(initialized.first()[1].toString()));

    auto reply = run(host, R"lua(
        assert(muxora.settings.get('user.preloaded')=='from-file')
        assert(muxora.settings.get('helper.mode')=='fast')
        assert(muxora.settings.get()['user.flag']==false)
        assert(muxora.settings.update({
          ['user.port']=2222,
          ['user.scale']=2.5,
          ['helper.mode']='safe',
          ['plugin.hosts']={'alpha','beta'},
        }))
        assert(not pcall(muxora.settings.update,{['user.port']=70000}))
        assert(not pcall(muxora.settings.update,{['helper.mode']='other'}))
        assert(not pcall(muxora.settings.update,{['plugin.hosts']={'alpha',1}}))
        return muxora.settings.get('user.port'), muxora.settings.get('plugin.hosts')
    )lua");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toInt(), 2222);
    QCOMPARE(reply.values[1].toStringList(), (QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}));

    host.unload();
    QVERIFY(!manager.settings().find(QStringLiteral("user.preloaded")));
    QVERIFY(!manager.settings().find(QStringLiteral("user.flag")));
    QVERIFY(!manager.settings().find(QStringLiteral("user.port")));
    QVERIFY(!manager.settings().find(QStringLiteral("helper.mode")));
    QVERIFY(!manager.settings().find(QStringLiteral("plugin.hosts")));

    initialized.clear();
    host.initialize(script, QStringLiteral("@scripts/plugin.lua"));
    QVERIFY(initialized.wait(10000) || !initialized.isEmpty());
    QVERIFY2(initialized.first()[0].toBool(), qPrintable(initialized.first()[1].toString()));
    reply = run(host, "return muxora.settings.get('user.port'), muxora.settings.get('helper.mode'), muxora.settings.get('plugin.hosts'), muxora.settings.get('user.flag')");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toInt(), 2222);
    QCOMPARE(reply.values[1].toString(), QStringLiteral("safe"));
    QCOMPARE(reply.values[2].toStringList(), (QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}));
    QCOMPARE(reply.values[3].toBool(), false);
}
void ScriptHostTest::invalidScriptSettingsAreRejected_data() {
    QTest::addColumn<QString>("chunkName");
    QTest::addColumn<QString>("code");
    const auto row = [](const char *name, const char *code, const char *chunk = "init.lua") {
        QTest::newRow(name) << QString::fromLatin1(chunk) << QString::fromLatin1(code);
    };
    row("non-table", "muxora.settings.register('user.bad')");
    row("builtin-override", "muxora.settings.register({id='tabs.multiline',type='boolean',default=true})");
    row("reserved-prefix-even-matching-script", "muxora.settings.register({id='window.extra',type='boolean',default=true})", "@scripts/window.lua");
    row("foreign-prefix", "muxora.settings.register({id='other.flag',type='boolean',default=true})", "@scripts/plugin.lua");
    row("init-is-not-a-prefix", "muxora.settings.register({id='init.flag',type='boolean',default=true})", "@User/init.lua");
    row("missing-dot", "muxora.settings.register({id='userflag',type='boolean',default=true})");
    row("duplicate-id", "muxora.settings.register({id='user.dup',type='boolean',default=false}); muxora.settings.register({id='user.dup',type='boolean',default=true})");
    row("unknown-field", "muxora.settings.register({id='user.bad',type='boolean',default=true,unknown=1})");
    row("unknown-type", "muxora.settings.register({id='user.bad',type='color',default='#ffffff'})");
    row("missing-default", "muxora.settings.register({id='user.bad',type='string'})");
    row("boolean-string-default", "muxora.settings.register({id='user.bad',type='boolean',default='true'})");
    row("integer-float-default", "muxora.settings.register({id='user.bad',type='integer',default=1.5})");
    row("integer-out-of-range", "muxora.settings.register({id='user.bad',type='integer',default=20,minimum=1,maximum=10})");
    row("integer-inverted-range", "muxora.settings.register({id='user.bad',type='integer',default=5,minimum=10,maximum=1})");
    row("enum-empty-choices", "muxora.settings.register({id='user.bad',type='string',enum={},default='a'})");
    row("enum-default-outside-choices", "muxora.settings.register({id='user.bad',type='string',enum={'a','b'},default='c'})");
    row("string-list-non-string", "muxora.settings.register({id='user.bad',type='stringList',default={'ok',2}})");
}
void ScriptHostTest::invalidScriptSettingsAreRejected() {
    QFETCH(QString, chunkName);
    QFETCH(QString, code);
    WindowManager manager;
    const auto before = manager.settings().definitions().size();
    ScriptHost host(&manager);
    QSignalSpy initialized(&host, &ScriptHost::initialized);
    host.initialize(code, chunkName);
    QVERIFY(initialized.wait(10000) || !initialized.isEmpty());
    QVERIFY(!initialized.first()[0].toBool());
    QCOMPARE(manager.settings().definitions().size(), before);
}
void ScriptHostTest::componentServicesFollowProviderLifetime() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    auto provider = std::make_unique<QObject>();
    bool correctThread = false;
    QVERIFY(host.registerService(
        "fixture.component_echo",
        [&](QString method, QVariantList args, QVariantMap) {
            correctThread = QThread::currentThread() == qApp->thread();
            return ScriptResult{true, {QVariantMap{{"method", method}, {"value", args.value(0)}}}, {}};
        },
        provider.get()));
    auto reply = run(host, "return muxora.call('fixture.component_echo','component payload')");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QVERIFY(correctThread);
    QCOMPARE(reply.values[0].toMap()["value"].toString(), QString("component payload"));
    provider.reset();
    reply = run(host, "return muxora.call('fixture.component_echo','removed')");
    QVERIFY(!reply.ok);
}
void ScriptHostTest::rejectedRegistrationsReleaseFunctionReferences() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    auto reply = run(host, R"(
      for i=1,3 do
        local cycle={};cycle.self=cycle
        local ok=pcall(function()
          muxora.commands.register({id='user.bad',title='Bad',extra=cycle},function()end)
        end)
        assert(not ok)
        ok=pcall(function()muxora.timers.after(-1,function()end)end)
        assert(not ok)
      end
      return true
    )");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
    QCOMPARE(host.resourceCounts()["commands"].toInt(), 0);
    QCOMPARE(host.resourceCounts()["timers"].toInt(), 0);
}
void ScriptHostTest::failingPeriodicCallbacksStopAndReleaseTheirReferences() {
    WindowManager manager;
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(initialize(host));
    QSignalSpy errors(&host, &ScriptHost::scriptError);
    auto reply = run(host, "muxora.timers.every(10,function()error('timer failure')end)");
    QVERIFY(reply.ok);
    QTRY_COMPARE(errors.size(), 1);
    QCOMPARE(host.resourceCounts()["timers"].toInt(), 0);
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
    reply = run(host, "muxora.events.on('user.failure',function()error('event failure')end)");
    QVERIFY(reply.ok);
    host.publishEvent("user.failure");
    QTRY_COMPARE(errors.size(), 2);
    QCOMPARE(host.resourceCounts()["subscriptions"].toInt(), 0);
    QTRY_COMPARE(host.runtime()->retainedCallbacks(), 0);
}
QTEST_MAIN(ScriptHostTest)
#include "script_host_test.moc"
