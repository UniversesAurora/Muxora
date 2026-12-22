// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QInputMethodEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QShortcut>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <functional>
#include <memory>

using namespace window_system;

namespace {
struct Fixture {
    WindowId window;
    TabId tab;
    PaneId pane;
};
// A Quick workspace whose panes are QML text editors.
struct Editors {
    explicit Editors(WindowManager& manager) : component(&engine), workspace(std::make_unique<QuickWorkspace>(manager))
    {
        component.setData("import QtQuick; TextEdit { width: 200; height: 100 }", QUrl());
        workspace->setContentFactory([this](const TabOptions&, PaneId pane) {
            auto* item = qobject_cast<QQuickItem*>(component.create());
            items.insert(pane, item);
            return item;
        });
    }
    [[nodiscard]] QQuickWindow* window(WindowId id) const { return workspace ? workspace->window(id) : nullptr; }
    [[nodiscard]] QString text(PaneId pane) const { return items.value(pane) ? items.value(pane)->property("text").toString() : QString(); }
    void clear(PaneId pane) const { if (auto item = items.value(pane)) item->setProperty("text", QString()); }
    QQmlEngine engine;
    QQmlComponent component;
    std::unique_ptr<QuickWorkspace> workspace;
    QHash<PaneId, QPointer<QQuickItem>> items;
};
Fixture createFixture(WindowManager& manager)
{
    Fixture fixture;
    fixture.window = manager.createWindow();
    fixture.tab = manager.addTab(fixture.window, {"Keyboard", "test.editor", {}});
    fixture.pane = manager.model().tab(fixture.tab)->activePane;
    return fixture;
}
// Shows the fixture's window and puts the keyboard in its editor.
bool focusEditor(WindowManager& manager, const Editors& editors, const Fixture& fixture)
{
    if (!QTest::qWaitFor([&] { return editors.window(fixture.window) && editors.items.value(fixture.pane); })) return false;
    auto* window = editors.window(fixture.window);
    window->requestActivate();
    if (!QTest::qWaitForWindowActive(window) || !manager.focusPane(fixture.tab, fixture.pane)) return false;
    return QTest::qWaitFor([&] { const auto editor = editors.items.value(fixture.pane); return editor && editor->hasActiveFocus(); });
}
QString statusMessage(QQuickWindow* window)
{
    const auto* message = window->contentItem()->findChild<QQuickItem*>(QStringLiteral("StatusMessage"));
    return message ? message->property("text").toString() : QString();
}
QVariantMap batch(QVariantList commands) { return {{"commands", std::move(commands)}}; }
QVariant step(const QString& id, QVariantMap args = {}) { return QVariantMap{{"command", id}, {"args", std::move(args)}}; }
}

class ShortcutDispatchTest : public QObject {
    Q_OBJECT
private slots:
    void findSurvivesRemovalInTheMiddle();
    void multipleBindingsRetainArgumentsAndPrimaryCompatibility();
    void bindingValidationIsAtomicAndNotifiesOnlyChanges();
    void compositeCommandsRetainTargetsAndUseIndividualArguments();
    void malformedCompositeDescriptionsHaveNoSideEffects();
    void compositeFailureAndDisabledCommandsStopTheSequence();
    void compositeDepthCapacityAndReentrantCyclesAreBounded();
    void callbacksCanMutateOrDestroyTheRegistry();
    void aChordTakesUpToFourKeys();
    void overrideReservesWithoutAdvancingAndAvoidsNativeShortcut();
    void invalidEscapeTimeoutAndModifierInputDoNotLeak();
    void focusAndWindowChangesCancelPendingChords();
    void exactBindingWinsOverAnEarlierLongerPrefix();
    void additionalBindingArgumentsDriveCompositeCommands();
    void compositesUseNewActiveContentWithinTheirOriginalWindow();
    void compositesCloseTheNewlyFocusedGroup();
    void compositeCommandsAbortWhenTheirSourceWindowDisappears();
    void compositeFirstStepRespectsItsCapturedContext();
    void changedBindingsAndInputMethodsCancelTheChord();
    void finishedOrCancelledChordsRestoreTheCurrentStatus();
    void disabledBindingsDoNotReserveNativeShortcutInput();
    void enabledCallbacksCanDestroyTheInputReceiver();
    void capturedContextIsRecheckedAfterEnabledCallbacks();
    void directTabCommandsKeepTheirOwnContextContract();
    void bindingSignalsCanDestroyTheManager();
    void dispatchFollowsCatalogAndBindingChanges();
    void conditionsAreCheckedAndStoredInOneSpelling();
    void conditionsChooseBetweenBindingsOfOneKey();
    void sourceThenConditionThenOrderDecide();
    void aFalseConditionDoesNotReserveAPrefix();
    void capturingContentGetsAllButTheSkippingCommands();
    void aPendingChordYieldsToCapturingContent();
};

void ShortcutDispatchTest::conditionsAreCheckedAndStoredInOneSpelling()
{
    CommandRegistry registry;
    for (const auto& id : {QStringLiteral("one"), QStringLiteral("two")})
        QVERIFY(registry.add({id, id, "Test", {}, {}, [](const CommandContext&) { return true; }}));
    const QKeySequence key("Ctrl+K");
    QVERIFY(!registry.setBindingsBatch({{"one", {{key}}}, {"two", {{key, {}, "a &&"}}}}));
    QVERIFY(registry.bindings("one").isEmpty());
    QString error;
    QVERIFY(!normalizedWhen("a &&", &error));
    QVERIFY(!error.isEmpty());
    // The same keys under another condition are another binding; the same
    // condition written differently is not.
    QVERIFY(registry.setBindings("one", {{key, {}, "a&&b"}, {key, {}, " (a) &&  b"}, {key, {}, "c"}}));
    QCOMPARE(registry.bindings("one").size(), 2);
    QCOMPARE(registry.bindings("one").first().when, QString("a && b"));
    QVERIFY(!registry.setBindings("one", {{key, {}, "a"}, {key, {{"n", 1}}, "a"}}));
}

void ShortcutDispatchTest::conditionsChooseBetweenBindingsOfOneKey()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QStringList ran;
    const auto add = [&](const QString& id, const QString& when) {
        QVERIFY(manager.commands().add({id, id, "Test", {}, {}, [&ran, id](const CommandContext&) { ran << id; return true; }}));
        QVERIFY(manager.commands().setBindings(id, {{QKeySequence("Ctrl+J"), {}, when}}));
    };
    add("a", "contentType == 'test.editor' && mode == 'a'");
    add("b", "mode == 'b'");
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
    QVERIFY(ran.isEmpty());
    QVERIFY(manager.setPaneContextKey(fixture.pane, "mode", "a"));
    QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
    QCOMPARE(ran, QStringList{"a"});
    // What the focused item declares is nearer than its pane.
    editors.items.value(fixture.pane)->setProperty("windowSystemContextKeys", QVariantMap{{"mode", "b"}});
    QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
    QCOMPARE(ran, (QStringList{"a", "b"}));
}

void ShortcutDispatchTest::sourceThenConditionThenOrderDecide()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QString ran;
    const QKeySequence key("Ctrl+J");
    for (const auto& id : {QStringLiteral("first"), QStringLiteral("second"), QStringLiteral("conditional"), QStringLiteral("extension"), QStringLiteral("user")})
        QVERIFY(manager.commands().add({id, id, "Test", {}, {}, [&ran, id](const CommandContext&) { ran = id; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    const auto press = [&] { ran.clear(); QTest::keyClick(editors.window(fixture.window), Qt::Key_J, Qt::ControlModifier); return ran; };
    QVERIFY(manager.commands().setBindingsBatch({{"first", {{key}}}, {"second", {{key}}}}));
    QCOMPARE(press(), QString("first"));
    QVERIFY(manager.commands().setBindings("conditional", {{key, {}, "textInputFocus"}}));
    QCOMPARE(press(), QString("conditional"));
    QVERIFY(manager.commands().setBindings("extension", {{key, {}, {}, BindingSource::Extension}}));
    QCOMPARE(press(), QString("extension"));
    QVERIFY(manager.commands().setBindings("user", {{key, {}, {}, BindingSource::User}}));
    QCOMPARE(press(), QString("user"));
}

void ShortcutDispatchTest::aFalseConditionDoesNotReserveAPrefix()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"chord", "Chord", "Test", {}, {}, [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(manager.commands().setBindings("chord", {{QKeySequence("Ctrl+J, X"), {}, "absent"}}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    QTest::keyClick(window, Qt::Key_J, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(calls, 0);
    QCOMPARE(editors.text(fixture.pane), QString("x"));
}

void ShortcutDispatchTest::capturingContentGetsAllButTheSkippingCommands()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int ordinary = 0, skipping = 0;
    QVERIFY(manager.commands().add({"ordinary", "Ordinary", "Test", QKeySequence("X"), {}, [&](const CommandContext&) { ++ordinary; return true; }}));
    QVERIFY(manager.commands().add({"skipping", "Skipping", "Test", QKeySequence("Y"), {}, [&](const CommandContext&) { ++skipping; return true; }}));
    manager.setCommandsToSkipContent({"skipping"});
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    auto* editor = editors.items.value(fixture.pane).data();
    editor->setProperty("windowSystemContextKeys", QVariantMap{{"contentCapturesKeys", true}});
    QTest::keyClick(window, Qt::Key_X);
    QTest::keyClick(window, Qt::Key_Y);
    QCOMPARE(ordinary, 0); QCOMPARE(skipping, 1);
    QCOMPARE(editors.text(fixture.pane), QString("x"));
    editor->setProperty("windowSystemContextKeys", {});
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(ordinary, 1);
}

void ShortcutDispatchTest::aPendingChordYieldsToCapturingContent()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"chord", "Chord", "Test", QKeySequence("Ctrl+K, Z"), {}, [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    const auto status = statusMessage(window);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QVERIFY(statusMessage(window) != status);
    editors.items.value(fixture.pane)->setProperty("windowSystemContextKeys", QVariantMap{{"contentCapturesKeys", true}});
    QTest::keyClick(window, Qt::Key_Z);
    QCOMPARE(calls, 0);
    QCOMPARE(editors.text(fixture.pane), QString("z"));
    QCOMPARE(statusMessage(window), status);
}

void ShortcutDispatchTest::findSurvivesRemovalInTheMiddle()
{
    CommandRegistry registry;
    const auto add = [&registry](const QString& id) {
        return registry.add({id, id, "Test", {}, {}, [](const CommandContext&) { return true; }});
    };
    QVERIFY(add(QStringLiteral("custom.a")));
    QVERIFY(add(QStringLiteral("custom.b")));
    QVERIFY(add(QStringLiteral("custom.c")));
    QVERIFY(registry.remove(QStringLiteral("custom.b")));

    const auto* command = registry.find(QStringLiteral("custom.c"));
    QVERIFY(command);
    QCOMPARE(command->id, QStringLiteral("custom.c"));
    QCOMPARE(command->title, QStringLiteral("custom.c"));
    QVERIFY(!registry.find(QStringLiteral("custom.b")));

    QStringList ids;
    for (const auto& entry : registry.commands()) ids.append(entry.id);
    QCOMPARE(ids, (QStringList{QStringLiteral("runCommands"), QStringLiteral("custom.a"),
                               QStringLiteral("custom.c")}));
}

void ShortcutDispatchTest::multipleBindingsRetainArgumentsAndPrimaryCompatibility()
{
    CommandRegistry registry;
    QVariantMap received;
    QVERIFY(registry.add({"host", "Host", "Test", QKeySequence("Ctrl+Q"), {},
                          [&](const CommandContext& context) { received = context.args; return true; }}));
    QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{{QKeySequence("Ctrl+Q"), {}}}));
    QVERIFY(registry.addBinding("host", {QKeySequence("Ctrl+K, A, 1"), {{"mode", "second"}}}));
    QCOMPARE(registry.bindings("host").size(), 2);
    QCOMPARE(registry.find("host")->shortcut, QKeySequence("Ctrl+Q"));
    QVERIFY(registry.removeBinding("host", 0));
    QCOMPARE(registry.find("host")->shortcut, QKeySequence("Ctrl+K, A, 1"));
    CommandContext context;
    context.args = registry.bindings("host").first().args;
    QVERIFY(registry.execute("host", context));
    QCOMPARE(received, (QVariantMap{{"mode", "second"}}));
    QVERIFY(registry.setShortcut("host", QKeySequence("Ctrl+W")));
    QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{{QKeySequence("Ctrl+W"), {}}}));
    QVERIFY(registry.setShortcut("host", {}));
    QVERIFY(registry.bindings("host").isEmpty());
    QVERIFY(registry.find("host")->shortcut.isEmpty());
}

void ShortcutDispatchTest::bindingValidationIsAtomicAndNotifiesOnlyChanges()
{
    CommandRegistry registry;
    QVERIFY(registry.add({"host", "Host", "Test", {}, {}, [](const CommandContext&) { return true; }}));
    int changes = 0;
    registry.setBindingsChangedHandler([&] { ++changes; });
    const CommandBinding binding{QKeySequence("Ctrl+K, 2"), {{"number", 2}}};
    QVERIFY(registry.setBindings("host", {binding, binding}));
    QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{binding}));
    QCOMPARE(changes, 1);
    QVERIFY(registry.setBindings("host", {binding}));
    QCOMPARE(changes, 1);
    QVERIFY(!registry.addBinding("host", {binding.sequence, {{"number", 3}}}));
    QVERIFY(!registry.addBinding("host", {{}, {}}));
    QVERIFY(!registry.setBindings("missing", {binding}));
    QVERIFY(!registry.removeBinding("host", 1));
    QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{binding}));
    QCOMPARE(changes, 1);
}

void ShortcutDispatchTest::compositeCommandsRetainTargetsAndUseIndividualArguments()
{
    CommandRegistry registry;
    CommandContext original{QUuid::createUuid(), QUuid::createUuid(), QUuid::createUuid(), QUuid::createUuid(), {}};
    QVector<CommandContext> received;
    for (const auto& id : {QStringLiteral("one"), QStringLiteral("two")})
        QVERIFY(registry.add({id, id, "Test", {}, {}, [&](const CommandContext& context) { received.append(context); return true; }}));
    original.args = batch({"one", step("runCommands", batch({step("two", {{"value", 42}})}))});
    QVERIFY(registry.execute("runCommands", original));
    QCOMPARE(received.size(), 2);
    for (const auto& context : received) {
        QCOMPARE(context.window, original.window); QCOMPARE(context.group, original.group);
        QCOMPARE(context.tab, original.tab); QCOMPARE(context.pane, original.pane);
    }
    QVERIFY(received[0].args.isEmpty());
    QCOMPARE(received[1].args, (QVariantMap{{"value", 42}}));
}

void ShortcutDispatchTest::malformedCompositeDescriptionsHaveNoSideEffects()
{
    CommandRegistry registry;
    int calls = 0;
    QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { ++calls; return true; }}));
    for (const auto& args : {QVariantMap{}, batch({}), QVariantMap{{"commands", "one"}},
                            batch({"one", 42}), batch({"one", QVariantMap{{"command", "one"}, {"args", 42}}}),
                            batch({"one", QVariantMap{{"command", 42}}}), batch({"one", ""})}) {
        CommandContext context; context.args = args;
        QVERIFY(!registry.execute("runCommands", context));
        QCOMPARE(calls, 0);
    }
}

void ShortcutDispatchTest::compositeFailureAndDisabledCommandsStopTheSequence()
{
    CommandRegistry registry;
    QStringList seen;
    QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { seen << "one"; return true; }}));
    QVERIFY(registry.add({"fail", "Fail", "Test", {}, {}, [&](const CommandContext&) { seen << "fail"; return false; }}));
    QVERIFY(registry.add({"disabled", "Disabled", "Test", {}, [](const CommandContext&) { return false; },
                          [&](const CommandContext&) { seen << "disabled"; return true; }}));
    for (const auto& middle : {QStringLiteral("fail"), QStringLiteral("disabled"), QStringLiteral("missing")}) {
        seen.clear(); CommandContext context; context.args = batch({"one", middle, "one"});
        QVERIFY(!registry.execute("runCommands", context));
        QCOMPARE(seen, middle == "fail" ? QStringList({"one", "fail"}) : QStringList({"one"}));
    }
}

void ShortcutDispatchTest::compositeDepthCapacityAndReentrantCyclesAreBounded()
{
    CommandRegistry registry;
    int calls = 0;
    QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { ++calls; return true; }}));
    QVariantMap args = batch({"one"});
    for (int i = 0; i < 17; ++i) args = batch({step("runCommands", args)});
    CommandContext context; context.args = args;
    QVERIFY(!registry.execute("runCommands", context)); QCOMPARE(calls, 0);
    QVariantList bounded;
    for (int i = 0; i < 256; ++i) bounded.append("one");
    context.args = batch(bounded);
    QVERIFY(registry.execute("runCommands", context)); QCOMPARE(calls, 256);
    calls = 0;
    QVariantList oversized;
    for (int i = 0; i < 257; ++i) oversized.append("one");
    context.args = batch(oversized);
    QVERIFY(!registry.execute("runCommands", context)); QCOMPARE(calls, 0);
    QVERIFY(registry.add({"cycle", "Cycle", "Test", {}, {}, [&](const CommandContext& target) {
        ++calls; return registry.execute("cycle", target);
    }}));
    QVERIFY(!registry.execute("cycle", {})); QCOMPARE(calls, 1);
    // Failure unwinds the invocation, so an independent later call still works.
    QVERIFY(registry.execute("one", {})); QCOMPARE(calls, 2);
}

void ShortcutDispatchTest::callbacksCanMutateOrDestroyTheRegistry()
{
    auto registry = std::make_unique<CommandRegistry>();
    QVERIFY(registry->add({"grow", "Grow", "Test", {}, [&](const CommandContext&) {
        for (int i = 0; i < 100; ++i) registry->add({QString::number(i), "Added", "Test", {}, {}, [](const CommandContext&) { return true; }});
        return true;
    }, [](const CommandContext&) { return true; }}));
    QVERIFY(registry->execute("grow", {}));
    QVERIFY(registry->add({"destroy", "Destroy", "Test", {}, [&](const CommandContext&) { registry.reset(); return true; },
                          [](const CommandContext&) { QTest::qFail("Execution after registry destruction", __FILE__, __LINE__); return true; }}));
    QVERIFY(!registry->execute("destroy", {})); QVERIFY(!registry);
    registry = std::make_unique<CommandRegistry>();
    QVERIFY(registry->add({"destroy", "Destroy", "Test", {}, {}, [&](const CommandContext&) { registry.reset(); return true; }}));
    QVERIFY(!registry->execute("destroy", {})); QVERIFY(!registry);
}

// The later keys of a chord may be bare letters and digits; none of them
// reaches the editor, and only the last runs the command.
void ShortcutDispatchTest::aChordTakesUpToFourKeys()
{
    const QList<int> keys{Qt::Key_K, Qt::Key_A, Qt::Key_2, Qt::Key_Z};
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", QKeySequence("Ctrl+K, A, 2, Z"), {},
        [&](const CommandContext& target) { ++calls; return target.window == fixture.window && target.tab == fixture.tab; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    for (qsizetype i = 0; i < keys.size(); ++i) {
        QTest::keyClick(window, Qt::Key(keys[i]), i == 0 ? Qt::ControlModifier : Qt::NoModifier);
        QCOMPARE(calls, i == keys.size() - 1 ? 1 : 0);
    }
    QVERIFY(editors.text(fixture.pane).isEmpty());
}

void ShortcutDispatchTest::overrideReservesWithoutAdvancingAndAvoidsNativeShortcut()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0, nativeCalls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", QKeySequence("Ctrl+K, 3"), {},
                                  [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    auto* native = new QShortcut(QKeySequence("Ctrl+K"), window);
    connect(native, &QShortcut::activated, this, [&] { ++nativeCalls; });
    // Each stroke goes through the shortcut override first; reserving it
    // must not advance the chord, or the press would count twice.
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QCOMPARE(calls, 0);
    QTest::keyClick(window, Qt::Key_3);
    QCOMPARE(calls, 1); QCOMPARE(nativeCalls, 0);
    QVERIFY(editors.text(fixture.pane).isEmpty());
}

void ShortcutDispatchTest::invalidEscapeTimeoutAndModifierInputDoNotLeak()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", QKeySequence("Ctrl+K, 3"), {},
                                  [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Shift);
    QTest::keyClick(window, Qt::Key_3);
    QCOMPARE(calls, 1);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier); QTest::keyClick(window, Qt::Key_X);
    QVERIFY(editors.text(fixture.pane).isEmpty()); QCOMPARE(calls, 1);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier); QTest::keyClick(window, Qt::Key_Escape);
    QVERIFY(editors.text(fixture.pane).isEmpty()); QCOMPARE(calls, 1);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    auto* timer = manager.findChild<QTimer*>("CommandChordTimer"); QVERIFY(timer && timer->isActive());
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTest::keyClick(window, Qt::Key_3);
    QCOMPARE(editors.text(fixture.pane), QString("3")); QCOMPARE(calls, 1);
}

void ShortcutDispatchTest::focusAndWindowChangesCancelPendingChords()
{
    WindowManager manager;
    Editors editors(manager);
    const auto first = createFixture(manager), second = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", QKeySequence("Ctrl+K, 3"), {},
                                  [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, second));
    QVERIFY(focusEditor(manager, editors, first));
    auto* window = editors.window(first.window);
    // A click moves the keyboard somewhere new, even within the editor.
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    const auto* editor = editors.items.value(first.pane).data();
    QTest::mouseClick(window, Qt::LeftButton, {}, editor->mapToScene(QPointF(10, 10)).toPoint());
    QTest::keyClick(window, Qt::Key_3);
    QCOMPARE(editors.text(first.pane), QString("3")); QCOMPARE(calls, 0);
    // Turning to another window cancels too; the next stroke types there.
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QVERIFY(focusEditor(manager, editors, second));
    QTest::keyClick(editors.window(second.window), Qt::Key_3);
    QCOMPARE(editors.text(second.pane), QString("3")); QCOMPARE(calls, 0);
}

void ShortcutDispatchTest::exactBindingWinsOverAnEarlierLongerPrefix()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto fixture = createFixture(manager);
    int shorter = 0, longer = 0;
    QVERIFY(manager.commands().add({"longer", "Longer", "Test", QKeySequence("Ctrl+Alt+J, 1"), {},
                                  [&](const CommandContext&) { ++longer; return true; }}));
    QVERIFY(manager.commands().add({"shorter", "Shorter", "Test", QKeySequence("Ctrl+Alt+J"), {},
                                  [&](const CommandContext&) { ++shorter; return true; }}));
    QTRY_VERIFY(workspace.window(fixture.window));
    manager.showWindow(fixture.window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(fixture.window)));
    workspace.window(fixture.window)->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(workspace.window(fixture.window)));
    QTest::keyClick(workspace.window(fixture.window), Qt::Key_J, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(shorter, 1); QCOMPARE(longer, 0);
}

void ShortcutDispatchTest::additionalBindingArgumentsDriveCompositeCommands()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QList<int> calls;
    QVERIFY(manager.commands().add({"host", "Host", "Test", {}, {}, [&](const CommandContext& target) {
        calls.append(target.args.value("value").toInt()); return target.tab == fixture.tab;
    }}));
    QVERIFY(manager.commands().setBindings("runCommands", {
        {QKeySequence("Ctrl+Alt+7"), batch({step("host", {{"value", 1}}), step("host", {{"value", 2}})})},
        {QKeySequence("Ctrl+Alt+8"), batch({step("host", {{"value", 3}})})}
    }));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    QTest::keyClick(window, Qt::Key_7, Qt::ControlModifier | Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_8, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(calls, (QList<int>{1, 2, 3})); QVERIFY(editors.text(fixture.pane).isEmpty());
}

void ShortcutDispatchTest::compositesUseNewActiveContentWithinTheirOriginalWindow()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    QSet<PaneId> built;
    workspace.setContentFactory([&built](const TabOptions&, PaneId pane) { built.insert(pane); return new QQuickItem; });
    const auto fixture = createFixture(manager);
    TabId created;
    QVERIFY(manager.commands().add({"host.new", "New", "Test", {}, {}, [&](const CommandContext& target) {
        created = manager.addTab(target.window, {"New", "test.editor", {}}, target.group);
        return !created.isNull();
    }}));
    QVERIFY(manager.execute("runCommands", batch({"host.new", "pane.split.right"}), fixture.window));
    QVERIFY(!created.isNull());
    QCOMPARE(manager.model().panes(created).size(), 2);
    QCOMPARE(manager.model().panes(fixture.tab).size(), 1);
    // The Quick workspace builds the split pane's content.
    QTRY_VERIFY(built.contains(manager.model().panes(created).last()));
}

void ShortcutDispatchTest::compositesCloseTheNewlyFocusedGroup()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto fixture = createFixture(manager);
    const auto group = manager.model().groupForTab(fixture.tab);
    const auto next = manager.addTab(fixture.window, {"Right", "test.editor", {}});
    QVERIFY(!next.isNull());
    QVERIFY(manager.moveTab(next, group, Placement::Right));
    QTRY_VERIFY(workspace.window(fixture.window));
    manager.showWindow(fixture.window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(fixture.window)));
    QVERIFY(manager.activateTab(fixture.tab));
    QVERIFY(manager.execute("runCommands", batch({"workspace.focusGroup.right", "workspace.closeTab"}), fixture.window));
    QVERIFY(manager.model().tab(fixture.tab));
    QVERIFY(!manager.model().tab(next));
}

void ShortcutDispatchTest::compositeCommandsAbortWhenTheirSourceWindowDisappears()
{
    WindowManager manager;
    const auto fixture = createFixture(manager), other = createFixture(manager);
    int secondCalls = 0;
    QVERIFY(manager.commands().add({"remove", "Remove", "Test", {}, {}, [&](const CommandContext& target) {
        return manager.requestCloseWindow(target.window);
    }}));
    QVERIFY(manager.commands().add({"second", "Second", "Test", {}, {}, [&](const CommandContext&) { ++secondCalls; return true; }}));
    QVERIFY(!manager.execute("runCommands", batch({"remove", "second"}), fixture.window));
    QCOMPARE(secondCalls, 0); QVERIFY(!manager.model().window(fixture.window));
    QVERIFY(manager.model().window(other.window));
}

void ShortcutDispatchTest::compositeFirstStepRespectsItsCapturedContext()
{
    WindowManager manager;
    const auto fixture = createFixture(manager);
    auto captured = manager.context(fixture.window);
    const auto other = manager.addTab(fixture.window, {"Other", "test.editor", {}});
    QVector<TabId> received;
    QVERIFY(manager.commands().add({"record", "Record", "Test", {}, {}, [&](const CommandContext& target) {
        received.append(target.tab); return true;
    }}));
    captured.args = batch({"record", "record"});
    QVERIFY(manager.executeInContext("runCommands", captured));
    QCOMPARE(received, (QVector<TabId>{fixture.tab, other}));
}

void ShortcutDispatchTest::changedBindingsAndInputMethodsCancelTheChord()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", QKeySequence("Ctrl+K, 3"), {},
                                  [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    auto* editor = editors.items.value(fixture.pane).data();
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QVERIFY(manager.commands().setShortcut("host.chord", QKeySequence("Ctrl+K, 4")));
    QTest::keyClick(window, Qt::Key_4);
    QCOMPARE(calls, 0); QCOMPARE(editors.text(fixture.pane), QString("4"));
    editors.clear(fixture.pane);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QInputMethodEvent preedit(QStringLiteral("拼"), {});
    QCoreApplication::sendEvent(editor, &preedit);
    QTest::keyClick(window, Qt::Key_4);
    QCOMPARE(calls, 0);
    QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
    QInputMethodEvent commit; commit.setCommitString(QStringLiteral("拼"));
    QCoreApplication::sendEvent(editor, &commit);
    QTest::keyClick(window, Qt::Key_4);
    QCOMPARE(calls, 0);
}

void ShortcutDispatchTest::finishedOrCancelledChordsRestoreTheCurrentStatus()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    const QKeySequence chord("Ctrl+K, Ctrl+G, 3");
    QString finish;
    int calls = 0;
    QVERIFY(manager.commands().add({"host.chord", "Chord", "Test", chord, {},
        [&](const CommandContext&) {
            ++calls;
            if (finish == "command-message") manager.setStatus(fixture.window, QStringLiteral("Command finished"));
            return finish != "command-failure";
        }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    auto* editor = editors.items.value(fixture.pane).data();
    auto* timer = manager.findChild<QTimer*>(QStringLiteral("CommandChordTimer"));
    QVERIFY(timer);
    const QList<QPair<QString, std::function<void()>>> ways{
        {"complete", [&] { QTest::keyClick(window, Qt::Key_3); }},
        {"command-message", [&] { QTest::keyClick(window, Qt::Key_3); }},
        {"command-failure", [&] { QTest::keyClick(window, Qt::Key_3); }},
        {"escape", [&] { QTest::keyClick(window, Qt::Key_Escape); }},
        {"invalid", [&] { QTest::keyClick(window, Qt::Key_X); }},
        {"timeout", [&] { QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection); }},
        {"focus", [&] { QTest::mouseClick(window, Qt::LeftButton, {}, editor->mapToScene(QPointF(10, 10)).toPoint()); }},
        {"input-method", [&] {
            QInputMethodEvent input(QStringLiteral("拼"), {});
            QCoreApplication::sendEvent(editor, &input);
            QInputMethodEvent cancel; // Drops the composition, so no text remains.
            QCoreApplication::sendEvent(editor, &cancel);
        }},
        {"bindings", [&] { QVERIFY(manager.commands().setShortcut("host.chord", QKeySequence("Ctrl+K, 4"))); }},
        {"catalog", [&] { QVERIFY(manager.commands().add({"host.added", "Added", "Test", {}, {}, [](const CommandContext&) { return true; }})); }}};
    for (const auto& [name, act] : ways) {
        finish = name;
        calls = 0;
        manager.setStatus(fixture.window, QStringLiteral("Saved"));
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY2(statusMessage(window).contains(QStringLiteral("Ctrl+K")), qPrintable(name));
        QTest::keyClick(window, Qt::Key_G, Qt::ControlModifier);
        QTRY_VERIFY2(statusMessage(window).contains(QStringLiteral("Ctrl+G")), qPrintable(name));
        // A background status update must survive the temporary waiting message.
        manager.setStatus(fixture.window, QStringLiteral("Saved while waiting"));
        QCoreApplication::processEvents();
        QVERIFY2(statusMessage(window).contains(QStringLiteral("Ctrl+G")), qPrintable(name));
        act();
        QVERIFY2(calls == (name == "complete" || name.startsWith("command-") ? 1 : 0), qPrintable(name));
        const auto expected = name == "command-message" ? QStringLiteral("Command finished") : QStringLiteral("Saved while waiting");
        QTRY_VERIFY2(statusMessage(window) == expected, qPrintable(name));
        QVERIFY2(editors.text(fixture.pane).isEmpty(), qPrintable(name));
        QVERIFY(manager.commands().setShortcut("host.chord", chord));
    }
}

void ShortcutDispatchTest::disabledBindingsDoNotReserveNativeShortcutInput()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto fixture = createFixture(manager);
    QVERIFY(manager.commands().add({"disabled", "Disabled", "Test", QKeySequence("Ctrl+Alt+J"),
                                  [](const CommandContext&) { return false; }, [](const CommandContext&) { return true; }}));
    QTRY_VERIFY(workspace.window(fixture.window));
    QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_J, Qt::ControlModifier | Qt::AltModifier);
    override.ignore(); QGuiApplication::sendEvent(workspace.window(fixture.window), &override);
    QVERIFY(!override.isAccepted());
    auto* timer = manager.findChild<QTimer*>("CommandChordTimer"); QVERIFY(timer && !timer->isActive());
}

void ShortcutDispatchTest::enabledCallbacksCanDestroyTheInputReceiver()
{
    // A Quick window receives the keys; the host may tear the whole
    // presentation down from an enabled callback.
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QTRY_VERIFY(editors.window(fixture.window));
    const QPointer<QQuickWindow> receiver(editors.window(fixture.window));
    QVERIFY(manager.commands().add({"host.destroyInput", "Destroy input", "Test", QKeySequence("Ctrl+Alt+J"),
        [&](const CommandContext&) { editors.workspace.reset(); return false; }, [](const CommandContext&) { return true; }}));
    QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_J, Qt::ControlModifier | Qt::AltModifier);
    override.ignore(); QCoreApplication::sendEvent(receiver.data(), &override);
    QVERIFY(!receiver);
    QVERIFY(manager.model().tab(fixture.tab));
}

void ShortcutDispatchTest::capturedContextIsRecheckedAfterEnabledCallbacks()
{
    WindowManager manager;
    const auto fixture = createFixture(manager);
    const auto captured = manager.context(fixture.window);
    const auto remaining = manager.addTab(fixture.window, {"Remaining", "test.editor", {}});
    int executions = 0;
    int closedTargets = 0;
    QVERIFY(manager.commands().add({"host.closeDuringValidation", "Close during validation", "Test", {},
        [&](const CommandContext& target) {
            // Closing refreshes menus, which may query this predicate again
            // for another active tab. Mutate only the captured target once.
            if (target.tab == captured.tab && closedTargets == 0) {
                ++closedTargets;
                return manager.closeTab(target.tab);
            }
            return true;
        },
        [&](const CommandContext&) { ++executions; return true; }}));
    QVERIFY(!manager.executeInContext("host.closeDuringValidation", captured));
    QCOMPARE(executions, 0);
    QCOMPARE(closedTargets, 1);
    QVERIFY(!manager.model().tab(fixture.tab));
    QVERIFY(manager.model().tab(remaining));
}

void ShortcutDispatchTest::directTabCommandsKeepTheirOwnContextContract()
{
    WindowManager manager;
    const auto fixture = createFixture(manager);
    auto selected = manager.context(fixture.window);
    const auto other = manager.addTab(fixture.window, {"Other", "test.editor", {}});
    selected.tab = other;
    int executions = 0;
    TabId target;
    QVERIFY(manager.commands().add({"host.tabOnly", "Tab only", "Test", {},
        [&](const CommandContext& context) { return manager.model().tab(context.tab) != nullptr; },
        [&](const CommandContext& context) { target = context.tab; ++executions; return true; }}));
    QVERIFY(manager.commands().execute("host.tabOnly", selected));
    QCOMPARE(target, other);
    QCOMPARE(executions, 1);
    // An old pane from another tab is invalid for captured UI execution even
    // though this direct, tab-scoped command deliberately does not use it.
    QVERIFY(!manager.executeInContext("host.tabOnly", selected));
    QCOMPARE(executions, 1);
}

void ShortcutDispatchTest::bindingSignalsCanDestroyTheManager()
{
    auto manager = std::make_unique<WindowManager>();
    QPointer<WindowManager> guarded(manager.get());
    connect(manager.get(), &WindowManager::commandsChanged, this, [&] { manager.reset(); });
    QVERIFY(!manager->commands().setShortcut("runCommands", QKeySequence("Ctrl+Alt+7")));
    QVERIFY(!guarded);
}

void ShortcutDispatchTest::dispatchFollowsCatalogAndBindingChanges()
{
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QStringList calls;
    const auto record = [&calls](QString id) {
        return [&calls, id](const CommandContext&) { calls.append(id); return true; };
    };
    QVERIFY(focusEditor(manager, editors, fixture));
    auto* window = editors.window(fixture.window);
    // The first stroke builds the dispatch index; later edits must invalidate it.
    QTest::keyClick(window, Qt::Key_F7, Qt::ControlModifier | Qt::AltModifier);
    QVERIFY(calls.isEmpty());
    QVERIFY(manager.commands().add({"host.first", "First", "Test", QKeySequence("Ctrl+Alt+F7"), {}, record("first")}));
    QTest::keyClick(window, Qt::Key_F7, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(calls, QStringList{"first"});
    QVERIFY(manager.commands().setShortcut("host.first", QKeySequence("Ctrl+Alt+F6, X")));
    QTest::keyClick(window, Qt::Key_F7, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(calls, QStringList{"first"});
    QTest::keyClick(window, Qt::Key_F6, Qt::ControlModifier | Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(calls, (QStringList{"first", "first"}));
    // Same first stroke in two commands keeps registry order for exact matches.
    QVERIFY(manager.commands().add({"host.second", "Second", "Test", QKeySequence("Ctrl+Alt+F6, X"), {}, record("second")}));
    QVERIFY(manager.commands().remove("host.first"));
    QTest::keyClick(window, Qt::Key_F6, Qt::ControlModifier | Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(calls, (QStringList{"first", "first", "second"}));
    QVERIFY(manager.commands().remove("host.second"));
    QTest::keyClick(window, Qt::Key_F6, Qt::ControlModifier | Qt::AltModifier);
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(calls, (QStringList{"first", "first", "second"}));
    // With no binding left, the unmodified stroke reaches the editor again.
    QCOMPARE(editors.text(fixture.pane), QStringLiteral("x"));
}

QTEST_MAIN(ShortcutDispatchTest)
#include "shortcut_dispatch_test.moc"
