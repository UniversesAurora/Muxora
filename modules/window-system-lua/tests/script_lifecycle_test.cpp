// SPDX-License-Identifier: MIT
#include <window_system_lua/script_host.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#endif

using namespace window_system;
using window_system_lua::ScriptHost;
namespace {
void settle() {
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
QHash<QString, int> ownedTypes(WindowManager &windows, QuickWorkspace &workspace, ScriptHost *scripts = nullptr) {
    QSet<QObject *> visited;
    const auto visit = [&](auto &&recurse, QObject *object) -> void {
        if (!object || visited.contains(object))
            return;
        visited.insert(object);
        for (auto *child : object->children())
            recurse(recurse, child);
    };
    visit(visit, &windows);
    visit(visit, &workspace);
    visit(visit, scripts);
    for (const auto id : windows.model().windowOrder())
        if (auto *window = workspace.window(id))
            visit(visit, window->contentItem());
    QHash<QString, int> types;
    for (auto *object : visited)
        ++types[QString::fromLatin1(object->metaObject()->className())];
    return types;
}
bool load(ScriptHost &host, const QString &source = {}) {
    QSignalSpy initialized(&host, &ScriptHost::initialized);
    host.initialize(source);
    if (initialized.isEmpty() && !initialized.wait(10000))
        return false;
    if (!initialized.first()[0].toBool())
        qWarning().noquote() << initialized.first()[1].toString();
    return initialized.first()[0].toBool();
}
lua_runtime::ScriptResult run(ScriptHost &host, QString source, CommandContext context = {}) {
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
                return qvariant_cast<lua_runtime::ScriptResult>(item[1]);
        finished.wait(50);
    }
    return {false, {}, "Job timed out"};
}
TabId addModelTab(WindowManager &manager, WindowId window, QString name = "Editor") {
    return manager.addTab(window, {std::move(name), "test.editor", {}});
}
void sample(ScriptHost &host, int generation) {
    QJsonObject values{{"generation", generation},
                       {"luaBytes", qint64(host.runtime()->memoryBytes())},
                       {"luaPeakBytes", qint64(host.runtime()->peakMemoryBytes())},
                       {"callbacks", host.runtime()->retainedCallbacks()},
                       {"pendingJobs", host.runtime()->pendingJobs()}};
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
                             sizeof(memory))) {
        values.insert("privateBytes", qint64(memory.PrivateUsage));
        values.insert("workingSetBytes", qint64(memory.WorkingSetSize));
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handles))
        values.insert("handles", qint64(handles));
    values.insert("gdiObjects", int(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS)));
    values.insert("userObjects", int(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS)));
#endif
    qInfo().noquote() << "LUA_LIFECYCLE" << QJsonDocument(values).toJson(QJsonDocument::Compact);
}
} // namespace

class ScriptLifecycleTest final : public QObject {
    Q_OBJECT
  private slots:
    void reloadingLiveComponentsReclaimsVmAndPresentationResources();
    void reloadingToolbarsKeepsTheirPlaces();
    void chordsBoundInLuaRunTheirFunctions();
    void windowDisplayStateUsesSharedCommands();
    void panelPoliciesCanBeConfiguredWithoutNestedExecution();
};

void ScriptLifecycleTest::reloadingLiveComponentsReclaimsVmAndPresentationResources() {
    WindowManager windows;
    QuickWorkspace workspace(windows);
    workspace.setContentFactory([](const window_system::TabOptions &, window_system::PaneId) { return new QQuickItem; });
    const auto root = windows.createWindow();
    const auto tab = windows.addTab(root, {"Retained", "fixture", {}});
    const auto floating = windows.createWindow(window_system::WindowKind::Floating, {}, root);
    windows.addTab(floating, {"Other", "fixture", {}});
    QTRY_VERIFY(workspace.window(root) && workspace.window(floating));
    const auto pane = windows.model().tab(tab)->activePane;
    QTRY_VERIFY(workspace.content(pane));
    const QPointer<QQuickItem> content = workspace.content(pane);
    settle();
    const auto originalTypes = ownedTypes(windows, workspace);
    const auto originalCommands = windows.commands().commands().size();
    auto scripts = std::make_unique<ScriptHost>(&windows);
    QSignalSpy errors(scripts.get(), &ScriptHost::scriptError);
    QHash<QString, int> activeTypes;
    const QString source = R"lua(
local retained=string.rep('x',128*1024)
muxora.commands.register({id='user.lifecycle',title='Lifecycle'},function()
  assert(#retained==128*1024)
end)
muxora.keymap.set({'ctrl+alt+f9 ctrl+alt+f10','ctrl+alt+f11'},'user.lifecycle')
assert(muxora.toolbars.register({id='user.lifecycle_tools',title='Lifecycle tools',commands={'user.lifecycle'}}))
assert(muxora.status.register({id='user.lifecycle_status',text='Ready'}))
muxora.timers.every(3600000,function()assert(#retained==128*1024)end)
local handled=0
muxora.events.on('fixture.output',function(_,event)
  handled=handled+1
  assert(event.data.index==handled and #retained==128*1024)
  assert(muxora.status.update('user.lifecycle_status',tostring(handled)))
end)
)lua";
    for (int generation = 1; generation <= 8; ++generation) {
        QVERIFY(load(*scripts, source));
        if (generation == 1) {
            QVERIFY(windows.setToolbarWidth(root, "user.lifecycle_tools", 137));
            QVERIFY(windows.setToolbarWidth(floating, "user.lifecycle_tools", 159));
        }
        QVERIFY(windows.execute("user.lifecycle", {}, root));
        for (int index = 1; index <= 4; ++index)
            scripts->publishEvent("fixture.output", QVariantMap{{"index", index}});
        QTRY_VERIFY(scripts->runtime()->pendingJobs() == 0 &&
                    scripts->resourceCounts()["deferred_events"].toInt() == 0);
        settle();
        QCOMPARE(errors.size(), 0);
        QCOMPARE(scripts->runtime()->retainedCallbacks(), 3);
        QCOMPARE(scripts->resourceCounts()["commands"].toInt(), 1);
        QCOMPARE(scripts->resourceCounts()["toolbars"].toInt(), 1);
        QCOMPARE(scripts->resourceCounts()["status_items"].toInt(), 1);
        QCOMPARE(scripts->resourceCounts()["timers"].toInt(), 1);
        QCOMPARE(scripts->resourceCounts()["subscriptions"].toInt(), 1);
        QCOMPARE(scripts->resourceCounts()["event_backlog_bytes"].toULongLong(), 0);
        QCOMPARE(windows.commands().commands().size(), originalCommands + 1);
        QCOMPARE(windows.toolbarState(root, "user.lifecycle_tools")->width, 137);
        QCOMPARE(windows.toolbarState(floating, "user.lifecycle_tools")->width, 159);
        QCOMPARE(workspace.content(pane), content.data());
        QVERIFY(scripts->runtime()->memoryBytes() > 128 * 1024);
        QVERIFY(scripts->runtime()->peakMemoryBytes() >= scripts->runtime()->memoryBytes());
        if (generation == 4)
            activeTypes = ownedTypes(windows, workspace, scripts.get());
        else if (generation > 4)
            QCOMPARE(ownedTypes(windows, workspace, scripts.get()), activeTypes);
        if (generation == 4 || generation == 8)
            sample(*scripts, generation);
    }
    QSignalSpy reset(scripts->runtime(), &lua_runtime::ScriptRuntime::resetFinished);
    scripts->unload();
    QTRY_COMPARE(reset.size(), 1);
    settle();
    QCOMPARE(scripts->runtime()->memoryBytes(), 0);
    QCOMPARE(scripts->runtime()->retainedCallbacks(), 0);
    QCOMPARE(scripts->runtime()->pendingJobs(), 0);
    for (const auto &count : scripts->resourceCounts())
        QCOMPARE(count.toLongLong(), 0);
    sample(*scripts, 0);
    scripts.reset();
    settle();
    QCOMPARE(ownedTypes(windows, workspace), originalTypes);
    QCOMPARE(windows.commands().commands().size(), originalCommands);
    QCOMPARE(workspace.content(pane), content.data());
}
// Bindings made in Lua reach their functions through a window's keyboard:
// several for one command, and two that share their first chord.
void ScriptLifecycleTest::chordsBoundInLuaRunTheirFunctions() {
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    ScriptHost host(&manager);
    QVERIFY(load(host, R"lua(
        ran={}
        muxora.commands.register({id='user.first',title='First'},function(ctx)
            assert(ctx.tab~='');table.insert(ran,'first')
        end)
        muxora.keymap.set({'ctrl+alt+f9 x','ctrl+alt+f11'},'user.first')
        muxora.keymap.set('ctrl+alt+f9 y',function()table.insert(ran,'second')end)
    )lua"));
    QTRY_VERIFY(workspace.window(window));
    auto *view = workspace.window(window);
    view->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(view));
    constexpr auto chord = Qt::ControlModifier | Qt::AltModifier;
    QTest::keyClick(view, Qt::Key_F9, chord);
    QTest::keyClick(view, Qt::Key_X);
    QTest::keyClick(view, Qt::Key_F9, chord);
    QTest::keyClick(view, Qt::Key_Y);
    QTest::keyClick(view, Qt::Key_F11, chord);
    const auto reply = run(host, "return table.concat(ran,' ')");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QCOMPARE(reply.values[0].toString(), QStringLiteral("first second first"));
}
void ScriptLifecycleTest::windowDisplayStateUsesSharedCommands() {
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    QTRY_VERIFY(workspace.window(window));
    ScriptHost host(&manager);
    QVERIFY(load(host));
    const auto reply = run(host, R"lua(
        assert(muxora.windows.set_state(nil,'maximized'))
        assert(muxora.windows.state().maximized)
        assert(muxora.commands.execute('window.minimize'))
        assert(muxora.windows.state().minimized)
        assert(muxora.windows.set_state(nil,'normal'))
        local state=muxora.windows.state()
        assert(not state.maximized and not state.minimized and state.mode=='normal')
        assert(muxora.windows.set_mode(nil,'group'))
        assert(muxora.commands.execute('window.restore'))
        assert(muxora.windows.state().mode=='normal')
        assert(not pcall(muxora.windows.set_state,nil,'unknown'))
    )lua",
                           manager.context(window));
    QVERIFY2(reply.ok, qPrintable(reply.error));
}
void ScriptLifecycleTest::panelPoliciesCanBeConfiguredWithoutNestedExecution() {
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    addModelTab(manager, window);
    QTRY_VERIFY(workspace.window(window));
    auto *view = workspace.window(window);
    view->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(view));
    ScriptHost host(&manager);
    QVERIFY(load(host));
    const auto panel = [](const QString &name) -> QQuickWindow * {
        for (auto *window : QGuiApplication::topLevelWindows())
            if (window->objectName() == name && window->isVisible())
                return qobject_cast<QQuickWindow *>(window);
        return nullptr;
    };
    // A press in the main window away from the panel above it.
    const auto pressOutside = [view](const QWindow *panel) {
        for (const QPoint corner : {QPoint(5, 5), QPoint(view->width() - 5, view->height() - 5), QPoint(5, view->height() - 5)})
            if (!panel->geometry().contains(view->mapToGlobal(corner))) {
                QTest::mouseClick(view, Qt::LeftButton, {}, corner);
                return true;
            }
        return false;
    };
    auto reply = run(host, "return muxora.ui.command_palette(nil,{modal=true,dismiss_on_outside=false})");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QTRY_VERIFY(panel("CommandPalette"));
    QPointer<QQuickWindow> palette(panel("CommandPalette"));
    QCOMPARE(palette->modality(), Qt::WindowModal);
    QVERIFY(pressOutside(palette));
    QCoreApplication::processEvents();
    QVERIFY(palette && palette->isVisible());
    QTest::keyClick(palette.data(), Qt::Key_Escape);
    QTRY_VERIFY(!palette);
    reply = run(host, "return muxora.ui.window_selector(nil,{modal=false,dismiss_on_outside=true})");
    QVERIFY2(reply.ok, qPrintable(reply.error));
    QTRY_VERIFY(panel("WindowSelector"));
    QPointer<QQuickWindow> selector(panel("WindowSelector"));
    QCOMPARE(selector->modality(), Qt::NonModal);
    QVERIFY(pressOutside(selector));
    QTRY_VERIFY(!selector);
    reply = run(host, "return muxora.ui.command_palette(nil,{modal='yes'})");
    QVERIFY(!reply.ok);
    QCoreApplication::processEvents();
    QVERIFY(!panel("CommandPalette"));
}
void ScriptLifecycleTest::reloadingToolbarsKeepsTheirPlaces() {
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
    const auto main = manager.createWindow();
    addModelTab(manager, main);
    QTRY_VERIFY(workspace.window(main));
    ScriptHost host(&manager);
    const auto source = [](bool extra) {
        return QString(R"(
      muxora.commands.register({id='user.first',title='First'},function()end)
      muxora.commands.register({id='user.second',title='Second'},function()end)
      assert(muxora.toolbars.register({id='user.tools',title='User tools',commands=%1}))
      assert(muxora.status.register({id='user.status',text='Value'}))
    )")
            .arg(extra ? "{'user.first','user.second'}" : "{'user.first'}");
    };
    QVERIFY(load(host, source(false)));
    QVERIFY(manager.moveToolbar(main, "user.tools", ToolbarArea::Bottom, 0));
    QVERIFY(manager.setToolbarWidth(main, "user.tools", 100));
    QVERIFY(manager.setToolbarVisible(main, "user.tools", false));
    QVERIFY(manager.setStatusItemVisible(main, "user.status", false));
    QVERIFY(load(host, source(true)));
    auto state = manager.toolbarState(main, "user.tools");
    QVERIFY(state);
    QCOMPARE(state->area, ToolbarArea::Bottom);
    QCOMPARE(state->width, 100);
    QVERIFY(!state->visible);
    QVERIFY(!manager.statusItemVisible(main, "user.status"));
    QVERIFY(load(host));
    QVERIFY(manager.toolbars().isEmpty());
    QVERIFY(!manager.statusItemIds().contains("user.status"));
    QVERIFY(!QJsonDocument(manager.saveLayout()).toJson().contains("user.tools"));
}
QTEST_MAIN(ScriptLifecycleTest)
#include "script_lifecycle_test.moc"
