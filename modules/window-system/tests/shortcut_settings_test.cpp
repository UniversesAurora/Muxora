// SPDX-License-Identifier: MIT
// Editing bindings on the Quick shortcuts page, by mouse and keyboard:
// recording sequences that continue with plain keys, several bindings of
// one command added, edited and removed on their own (runCommands
// included), runCommands arguments checked before they apply and run in
// their order, secondary bindings found by text and in conflicts, and
// searching by recorded keys without running or editing anything, and
// drafts kept against outside changes.
#include "quick_menu_test_support.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }

// A workbench with the shortcuts page open in an active window.
struct ShortcutsFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace;
    WindowId window;
    QQuickWindow* view = nullptr;
    QQuickItem* page = nullptr;

    // Commands the test adds come first, so the page lists them.
    bool open()
    {
        workspace = std::make_unique<QuickWorkspace>(*manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager->addTab(window, {QStringLiteral("Content")});
        if (!manager->execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, window)) return false;
        if (!QTest::qWaitFor([&] { return (view = workspace->window(window)); })) return false;
        view->requestActivate();
        if (!QTest::qWaitForWindowActive(view)) return false;
        return QTest::qWaitFor([&] { return (page = namedItem(view->contentItem(), QStringLiteral("ShortcutsPage"))) && page->width() > 0; });
    }
    ~ShortcutsFixture() { workspace.reset(); }
    QQuickItem* item(const char* name) const { return namedItem(page, QString::fromLatin1(name)); }
    void click(QQuickItem* target) const { QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(target)); }
    // Replaces a field's text by typing.
    void type(QQuickItem* field, const QString& text) const
    {
        click(field);
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Delete);
        for (const auto letter : text) QTest::keyClick(view, letter.toLatin1());
    }
    // Shows the command alone and selects it.
    bool search(const QString& id) const
    {
        type(item("ShortcutSearch"), id);
        auto* commands = item("ShortcutCommands");
        return QTest::qWaitFor([&] {
            const auto rows = commands->property("rows").toList();
            return rows.size() == 1 && rows.first().toMap().value("id") == id && commands->property("currentIndex").toInt() == 0;
        });
    }
    // Starts a new binding of the selected command and records keys in it.
    void add(const QVector<std::pair<Qt::Key, Qt::KeyboardModifiers>>& keys) const
    {
        click(item("AddShortcut"));
        static_cast<void>(QTest::qWaitFor([&] { return item("ShortcutCapture")->hasActiveFocus(); }));
        for (const auto& [key, modifiers] : keys) QTest::keyClick(view, key, modifiers);
    }
    // The text can be taller than its box: typing starts in the box's middle.
    void arguments(const QString& json) const { type(item("ShortcutArguments"), json); }
    bool apply() const
    {
        auto* button = item("ApplyShortcut");
        if (!QTest::qWaitFor([&] { return button->isEnabled(); })) return false;
        click(button);
        return true;
    }
    QQuickItem* row(const char* table, int index) const
    {
        auto* list = namedItem(item(table), QStringLiteral("SettingTableRows"));
        QQuickItem* found = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(int, index));
        return found;
    }
    int count(const char* table) const { return item(table)->property("count").toInt(); }
    QString commandAt(int index) const { return item("ShortcutCommands")->property("rows").toList().value(index).toMap().value("id").toString(); }
    void run(const QVector<CommandBinding>& bindings) const
    {
        for (const auto& binding : bindings) {
            auto context = manager->context(window);
            context.args = binding.args;
            QVERIFY(manager->executeInContext(QStringLiteral("runCommands"), context));
        }
    }
};

const auto F10 = std::pair{Qt::Key_F10, Qt::KeyboardModifiers(Qt::ControlModifier | Qt::AltModifier)};
const auto F11 = std::pair{Qt::Key_F11, Qt::KeyboardModifiers(Qt::ControlModifier | Qt::AltModifier)};
} // namespace

class ShortcutSettingsTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void aSequenceContinuesWithPlainLettersDigitsAndTab();
    void bindingsAreAddedEditedAndRemovedOnTheirOwn();
    void runCommandsBindingsKeepTheirOwnSteps();
    void runCommandsArgumentsAreCheckedAndRunInOrder();
    void secondaryBindingsCountInSearchAndConflicts();
    void recordedKeysSearchWithoutRunningOrEditing();
    void aDraftSurvivesAnOutsideChangeAndCannotOverwriteIt();
};

// After a combination, plain letters, digits and Tab continue the sequence
// rather than move the focus; the new binding joins the existing one.
void ShortcutSettingsTest::aSequenceContinuesWithPlainLettersDigitsAndTab()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    const auto original = f.manager->commands().bindings(id);
    QVERIFY(f.search(id));
    f.add({{Qt::Key_K, Qt::ControlModifier | Qt::AltModifier}, {Qt::Key_G, Qt::NoModifier}, {Qt::Key_7, Qt::NoModifier}});
    auto* capture = f.item("ShortcutCapture");
    QCOMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+K, G, 7"));
    QTest::keyClick(f.view, Qt::Key_Tab);
    QCOMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+K, G, 7, Tab"));
    QVERIFY(capture->hasActiveFocus());
    // Four strokes are a whole sequence; Backspace clears it to start anew.
    QTest::keyClick(f.view, Qt::Key_Backspace);
    QCOMPARE(capture->property("sequence").toString(), QString());
    QTest::keyClick(f.view, Qt::Key_K, Qt::ControlModifier | Qt::AltModifier);
    for (const auto key : {Qt::Key_G, Qt::Key_7, Qt::Key_Tab}) QTest::keyClick(f.view, key);
    QVERIFY(f.apply());
    QTRY_COMPARE(f.manager->commands().bindings(id).size(), original.size() + 1);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().sequence, QKeySequence(QStringLiteral("Ctrl+Alt+K, G, 7, Tab")));
}

// A second binding takes its own keys and arguments; editing or removing it
// leaves the first, and the command's shortcut is the first again.
void ShortcutSettingsTest::bindingsAreAddedEditedAndRemovedOnTheirOwn()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    const auto original = f.manager->commands().bindings(id);
    QCOMPARE(original.size(), 1);
    QVERIFY(f.search(id));
    f.add({F10});
    f.arguments(QStringLiteral(R"({"source":"secondary","count":2})"));
    QVERIFY(f.apply());
    QTRY_COMPARE(f.manager->commands().bindings(id).size(), 2);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().args.value(QStringLiteral("count")).toInt(), 2);
    QTRY_COMPARE(f.count("ShortcutBindings"), 2);
    f.click(f.row("ShortcutBindings", 1));
    QTRY_COMPARE(f.item("ShortcutCapture")->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F10"));
    f.click(f.item("ShortcutCapture"));
    QTest::keyClick(f.view, Qt::Key_F11, Qt::ControlModifier | Qt::AltModifier);
    QVERIFY(f.apply());
    QTRY_COMPARE(f.manager->commands().bindings(id).last().sequence, QKeySequence(QStringLiteral("Ctrl+Alt+F11")));
    QCOMPARE(f.manager->commands().bindings(id).size(), 2);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().args.value(QStringLiteral("count")).toInt(), 2);
    f.click(f.item("ClearShortcut"));
    QTRY_COMPARE(f.manager->commands().bindings(id), original);
    QCOMPARE(f.manager->commands().find(id)->shortcut, original.first().sequence);
}

// Each runCommands binding keeps its own steps: editing the first binding's
// steps leaves its keys and the second binding, and removing it leaves the
// second.
void ShortcutSettingsTest::runCommandsBindingsKeepTheirOwnSteps()
{
    ShortcutsFixture f;
    QStringList events;
    QVERIFY(f.manager->commands().add({"test.step", "Step", {}, {}, {},
        [&events](const CommandContext& context) { events.append(context.args.value("value").toString()); return true; }}));
    QVERIFY(f.open());
    QVERIFY(f.search(QStringLiteral("runCommands")));
    for (const auto& [keys, steps] : {std::pair{F10, QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"A1"}},{"command":"test.step","args":{"value":"A2"}}]})")},
                                      std::pair{F11, QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"B1"}}]})")}}) {
        const auto before = f.manager->commands().bindings(QStringLiteral("runCommands")).size();
        f.add({keys});
        f.arguments(steps);
        QVERIFY(f.apply());
        QTRY_COMPARE(f.manager->commands().bindings(QStringLiteral("runCommands")).size(), before + 1);
    }
    const auto original = f.manager->commands().bindings(QStringLiteral("runCommands"));
    QCOMPARE(original.size(), 2);
    QTRY_COMPARE(f.count("ShortcutBindings"), 2);
    f.run(original);
    QCOMPARE(events, QStringList({"A1", "A2", "B1"}));
    f.click(f.row("ShortcutBindings", 0));
    QTRY_COMPARE(f.item("ShortcutCapture")->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F10"));
    f.arguments(QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"edited A"}}]})"));
    QVERIFY(f.apply());
    QTRY_VERIFY(f.manager->commands().bindings(QStringLiteral("runCommands")).first().args != original.first().args);
    const auto edited = f.manager->commands().bindings(QStringLiteral("runCommands"));
    QCOMPARE(edited.size(), 2);
    QCOMPARE(edited.first().sequence, original.first().sequence);
    QCOMPARE(edited.last(), original.last());
    events.clear();
    f.run(edited);
    QCOMPARE(events, QStringList({"edited A", "B1"}));
    f.click(f.row("ShortcutBindings", 0));
    f.click(f.item("ClearShortcut"));
    QTRY_COMPARE(f.manager->commands().bindings(QStringLiteral("runCommands")), (QVector<CommandBinding>{original.last()}));
    QTRY_COMPARE(f.count("ShortcutBindings"), 1);
}

// runCommands is a regular command with help on its steps. Arguments that
// are not an object with existing commands and object arguments cannot
// apply, and leave the stored binding; valid steps run in their order.
void ShortcutSettingsTest::runCommandsArgumentsAreCheckedAndRunInOrder()
{
    ShortcutsFixture f;
    QStringList events;
    QVERIFY(f.manager->commands().add({QStringLiteral("test.first"), QStringLiteral("First"), {}, {}, {},
        [&events](const CommandContext&) { events.append(QStringLiteral("first")); return true; }}));
    QVERIFY(f.manager->commands().add({QStringLiteral("test.second"), QStringLiteral("Second"), {}, {}, {},
        [&events](const CommandContext& context) { events.append(context.args.value(QStringLiteral("value")).toString()); return true; }}));
    QVERIFY(f.open());
    QVERIFY(f.search(QStringLiteral("runCommands")));
    auto* help = f.item("ShortcutCommandHelp");
    QTRY_VERIFY(help->isVisible());
    QVERIFY(help->property("text").toString().contains(QStringLiteral("args.commands")));
    f.add({F10});
    f.arguments(QStringLiteral(R"({"commands":["test.first",{"command":"test.second","args":{"value":"second"}}]})"));
    QVERIFY(f.apply());
    QTRY_COMPARE(f.manager->commands().bindings(QStringLiteral("runCommands")).size(), 1);
    const auto stored = f.manager->commands().bindings(QStringLiteral("runCommands"));
    f.run(stored);
    QCOMPARE(events, QStringList({QStringLiteral("first"), QStringLiteral("second")}));
    auto* apply = f.item("ApplyShortcut");
    for (const auto& invalid : {QStringLiteral("{"), QStringLiteral("[]"), QStringLiteral(R"({"commands":[]})"),
                                QStringLiteral(R"({"commands":["missing.command"]})"),
                                QStringLiteral(R"({"commands":[{"command":"test.first","args":[]}]})")}) {
        f.arguments(invalid);
        QTRY_VERIFY2(!apply->isEnabled(), qPrintable(invalid));
        QVERIFY(!f.item("ShortcutDiagnostic")->property("text").toString().isEmpty());
        f.click(apply);
        QCOMPARE(f.manager->commands().bindings(QStringLiteral("runCommands")), stored);
    }
}

// A command's second binding finds it by its keys' text, and recording
// those keys for another command is a conflict that cannot apply.
void ShortcutSettingsTest::secondaryBindingsCountInSearchAndConflicts()
{
    ShortcutsFixture f;
    const QKeySequence secondary(QStringLiteral("Ctrl+Alt+F10"));
    QVERIFY(f.manager->commands().addBinding(QStringLiteral("window.select"), {secondary, {}}));
    QVERIFY(f.open());
    f.type(f.item("ShortcutSearch"), secondary.toString(QKeySequence::NativeText));
    QTRY_COMPARE(f.count("ShortcutCommands"), 1);
    QCOMPARE(f.commandAt(0), QStringLiteral("window.select"));
    QVERIFY(f.item("ShortcutCommands")->property("rows").toList().first().toMap().value("shortcut").toString()
        .contains(secondary.toString(QKeySequence::NativeText)));
    QVERIFY(f.search(QStringLiteral("workspace.closeTab")));
    f.add({F10});
    QTRY_VERIFY(!f.item("ShortcutDiagnostic")->property("text").toString().isEmpty());
    QVERIFY(!f.item("ApplyShortcut")->isEnabled());
}

// Recorded keys narrow the list stroke by stroke, to every binding that
// starts with them, and run nothing. A new recording starts afresh and may
// continue with plain keys; clearing the search shows every command again.
void ShortcutSettingsTest::recordedKeysSearchWithoutRunningOrEditing()
{
    ShortcutsFixture f;
    int executions = 0;
    const auto counted = [&executions](const CommandContext&) { ++executions; return true; };
    QVERIFY(f.manager->commands().add({QStringLiteral("test.recorded"), QStringLiteral("Recorded"), {},
        QKeySequence(QStringLiteral("Ctrl+Alt+F10, Ctrl+Alt+F11")), {}, counted}));
    QVERIFY(f.manager->commands().add({QStringLiteral("test.longer"), QStringLiteral("Longer"), {},
        QKeySequence(QStringLiteral("Ctrl+Alt+F10, G, 7")), {}, counted}));
    QVERIFY(f.manager->commands().add({QStringLiteral("test.otherModifiers"), QStringLiteral("Other modifiers"), {},
        QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F10")), {}, counted}));
    const auto original = f.manager->commands().bindings(QStringLiteral("test.recorded"));
    QVERIFY(f.open());
    auto* record = f.item("RecordShortcutSearch");
    auto* capture = f.item("ShortcutSearchCapture");
    QVERIFY(!capture->isVisible());
    f.click(record);
    QTRY_VERIFY(capture->isVisible() && capture->hasActiveFocus());
    QVERIFY(record->property("checked").toBool());
    QTest::keyClick(f.view, F10.first, F10.second);
    QTRY_COMPARE(f.count("ShortcutCommands"), 2);
    QTest::keyClick(f.view, F11.first, F11.second);
    QTRY_COMPARE(f.count("ShortcutCommands"), 1);
    QCOMPARE(f.commandAt(0), QStringLiteral("test.recorded"));
    f.click(record);
    QTRY_VERIFY(!capture->isVisible());
    QTRY_VERIFY(f.item("ShortcutSearch")->hasActiveFocus());
    QCOMPARE(f.count("ShortcutCommands"), 1);
    f.click(record);
    QTRY_VERIFY(capture->hasActiveFocus());
    QCOMPARE(capture->property("sequence").toString(), QString());
    QTest::keyClick(f.view, F10.first, F10.second);
    QTest::keyClick(f.view, Qt::Key_G);
    QTest::keyClick(f.view, Qt::Key_7);
    QTRY_COMPARE(f.count("ShortcutCommands"), 1);
    QCOMPARE(f.commandAt(0), QStringLiteral("test.longer"));
    QCOMPARE(executions, 0);
    auto* search = f.item("ShortcutSearch");
    search->forceActiveFocus();
    QTRY_VERIFY(search->hasActiveFocus());
    capture->forceActiveFocus();
    QTRY_VERIFY(capture->hasActiveFocus());
    QTest::keyClick(f.view, Qt::Key_Delete);
    QCOMPARE(capture->property("sequence").toString(), QString());
    QCOMPARE(search->property("text").toString(), QString());
    QTRY_VERIFY(f.count("ShortcutCommands") > 3);
    QCOMPARE(executions, 0);
    QCOMPARE(f.manager->commands().bindings(QStringLiteral("test.recorded")), original);
}

// Keys being edited stay when the binding changes elsewhere, and can neither
// replace nor remove it; choosing the command again shows the new binding.
void ShortcutSettingsTest::aDraftSurvivesAnOutsideChangeAndCannotOverwriteIt()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    QVERIFY(f.search(id));
    auto* capture = f.item("ShortcutCapture");
    f.click(capture);
    QTest::keyClick(f.view, F11.first, F11.second);
    QVERIFY(f.manager->commands().setShortcut(id, QKeySequence(QStringLiteral("Ctrl+Alt+F9"))));
    QTRY_VERIFY(!f.item("ApplyShortcut")->isEnabled() && !f.item("ClearShortcut")->isEnabled());
    QCOMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F11"));
    f.type(f.item("ShortcutSearch"), QStringLiteral("workspace."));
    QTRY_VERIFY(f.count("ShortcutCommands") > 1);
    QVERIFY(f.search(id));
    QTRY_COMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F9"));
}

QTEST_MAIN(ShortcutSettingsTest)
#include "shortcut_settings_test.moc"
