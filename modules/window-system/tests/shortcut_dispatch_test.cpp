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
#include <QTest>
#include "quick_menu_test_support.hpp"
#include "support/test_main.hpp"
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
    const auto* message = quick_menu_test::namedItem(window->contentItem(), QStringLiteral("StatusPart/message"));
    return message ? message->property("text").toString() : QString();
}
QVariantMap batch(QVariantList commands) { return {{"commands", std::move(commands)}}; }
QVariant step(const QString& id, QVariantMap args = {}) { return QVariantMap{{"command", id}, {"args", std::move(args)}}; }
}

class ShortcutDispatchTest : public QObject {
    Q_OBJECT
private slots:
    void aChordTakesUpToFourKeys();
    void overrideReservesWithoutAdvancingAndAvoidsNativeShortcut();
    void invalidEscapeTimeoutAndModifierInputDoNotLeak();
    void focusAndWindowChangesCancelPendingChords();
    void exactBindingWinsOverAnEarlierLongerPrefix();
    void additionalBindingArgumentsDriveCompositeCommands();
    void compositesUseNewActiveContentWithinTheirOriginalWindow();
    void changedBindingsAndInputMethodsCancelTheChord();
    void finishedOrCancelledChordsRestoreTheCurrentStatus();
    void disabledBindingsDoNotReserveNativeShortcutInput();
    void lettersWorkInALayoutWithoutThem_data();
    void lettersWorkInALayoutWithoutThem();
    void enabledCallbacksCanDestroyTheInputReceiver();
    void dispatchFollowsCatalogAndBindingChanges();
    void conditionsChooseBetweenBindingsOfOneKey();
    void sourceThenConditionThenOrderDecide();
    void aFalseConditionDoesNotReserveAPrefix();
    void capturingContentGetsAllButTheSkippingCommands();
    void findsACharacterHoweverItIsTyped_data();
    void findsACharacterHoweverItIsTyped();
    void aPendingChordYieldsToCapturingContent();
};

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

void ShortcutDispatchTest::findsACharacterHoweverItIsTyped_data()
{
    QTest::addColumn<QString>("shortcut");
    QTest::addColumn<Qt::Key>("key");
    QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
    QTest::addColumn<QString>("text");
    QTest::newRow("on the number pad") << "Enter" << Qt::Key_Enter << Qt::KeyboardModifiers(Qt::KeypadModifier) << "\r";
#ifdef Q_OS_WIN
    QTest::newRow("with AltGr") << "{" << Qt::Key_BraceLeft << Qt::KeyboardModifiers(Qt::ControlModifier | Qt::AltModifier) << "{";
#endif
}

void ShortcutDispatchTest::findsACharacterHoweverItIsTyped()
{
    QFETCH(QString, shortcut);
    QFETCH(Qt::Key, key);
    QFETCH(Qt::KeyboardModifiers, modifiers);
    QFETCH(QString, text);
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    int calls = 0;
    QVERIFY(manager.commands().add({"found", "Found", "Test", QKeySequence(shortcut), {}, [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(focusEditor(manager, editors, fixture));
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QCoreApplication::sendEvent(editors.window(fixture.window), &press);
    QCOMPARE(calls, 1);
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
}

void ShortcutDispatchTest::lettersWorkInALayoutWithoutThem_data()
{
    QTest::addColumn<int>("character");
    QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
    QTest::addColumn<QStringList>("expected");
    constexpr int cyrillicEm = 0x041c; // On the key of V in the Russian layout.
    const QStringList latin{"latin"}, own{"own"};
    QTest::newRow("another-letter") << cyrillicEm << Qt::KeyboardModifiers(Qt::ControlModifier | Qt::ShiftModifier) << latin;
    QTest::newRow("no-character") << 0 << Qt::KeyboardModifiers(Qt::ControlModifier | Qt::ShiftModifier) << latin;
    QTest::newRow("bound-itself") << cyrillicEm << Qt::KeyboardModifiers(Qt::ControlModifier) << own;
    QTest::newRow("typed-with-altgr") << cyrillicEm << Qt::KeyboardModifiers(Qt::ControlModifier | Qt::AltModifier) << QStringList{};
}

// Users of other alphabets keep the shortcuts, on the keys that carry the letters.
void ShortcutDispatchTest::lettersWorkInALayoutWithoutThem()
{
#ifndef Q_OS_WIN
    QSKIP("Only Windows names the key by its Latin letter.");
#endif
    QFETCH(int, character);
    QFETCH(Qt::KeyboardModifiers, modifiers);
    WindowManager manager;
    Editors editors(manager);
    const auto fixture = createFixture(manager);
    QStringList calls;
    const auto record = [&calls](QString id) { return [&calls, id](const CommandContext&) { calls.append(id); return true; }; };
    QVERIFY(manager.commands().add({"latin", "Latin", "Test", {}, {}, record("latin")}));
    QVERIFY(manager.commands().setBindings("latin", {{QKeySequence("Ctrl+Shift+V")}, {QKeySequence("Ctrl+V")}, {QKeySequence("Ctrl+Alt+V")}}));
    QVERIFY(manager.commands().add({"own", "Own", "Test", QKeySequence(Qt::ControlModifier | Qt::Key(0x041c)), {}, record("own")}));
    QTRY_VERIFY(editors.window(fixture.window));
    constexpr quint32 virtualKeyV = 'V';
    QKeyEvent press(QEvent::KeyPress, character, modifiers, 0, virtualKeyV, 0);
    QCoreApplication::sendEvent(editors.window(fixture.window), &press);
    QTEST(calls, "expected");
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

WINDOW_SYSTEM_TEST_MAIN(ShortcutDispatchTest, "shortcut-dispatch", Gui)
#include "shortcut_dispatch_test.moc"
