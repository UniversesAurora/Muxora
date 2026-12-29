// SPDX-License-Identifier: MIT
// The shortcuts page as its user works with it: recording sequences that go
// on with plain keys, one line and one dialog for each binding, runCommands
// included, searching by the keys without running or changing anything, and
// a draft that cannot overwrite a change made elsewhere. What a search finds
// and what a draft is refused for is in shortcut_list_test.
#include "quick_menu_test_support.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QJsonObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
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
    // An item of a menu, whose window goes away with it.
    static void click(QQuickWindow* menu, const char* name)
    {
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, centre(namedItem(menu->contentItem(), QString::fromLatin1(name))));
    }
    // Replaces a field's text by typing.
    static void type(QQuickItem* field, const QString& text)
    {
        auto* window = field->window();
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Delete);
        for (const auto letter : text) QTest::keyClick(window, letter.toLatin1());
    }
    // Leaves only the lines of one command.
    void show(const QString& id) const { type(item("ShortcutSearch"), QStringLiteral("@command:") + id); }
    QAbstractItemModel* lines() const { return item("ShortcutTable")->property("model").value<QAbstractItemModel*>(); }
    int count() const { return lines()->rowCount(); }
    QVariant line(int row, const char* role) const { return lines()->index(row, 0).data(lines()->roleNames().key(role)); }
    void select(int row) const
    {
        auto* table = item("ShortcutTable");
        table->setProperty("currentIndex", row);
        QQuickItem* found = nullptr;
        QMetaObject::invokeMethod(namedItem(table, QStringLiteral("TableRows")), "itemAtIndex", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(int, row));
        QVERIFY(found);
        click(found);
    }
    static QQuickWindow* dialog()
    {
        for (auto* window : QGuiApplication::topLevelWindows())
            if (window->objectName() == QLatin1String("ShortcutDialog") && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
        return nullptr;
    }
    // Opens the dialog for the selected line by a button of the page.
    QQuickWindow* openDialog(const char* button) const
    {
        click(item(button));
        QQuickWindow* window = nullptr;
        if (!QTest::qWaitFor([&] { return (window = dialog()); }) || !QTest::qWaitForWindowActive(window)) return nullptr;
        // It is ready to record.
        return QTest::qWaitFor([&] { return namedItem(window->contentItem(), QStringLiteral("ShortcutKeys"))->hasActiveFocus(); }) ? window : nullptr;
    }
    using Keys = QVector<std::pair<Qt::Key, Qt::KeyboardModifiers>>;
    static void press(QQuickWindow* window, const Keys& keys)
    {
        for (const auto& [key, modifiers] : keys) QTest::keyClick(window, key, modifiers);
    }
    static QQuickItem* field(const char* name) { return namedItem(dialog()->contentItem(), QString::fromLatin1(name)); }
    static QString recorded() { return field("ShortcutKeys")->property("sequence").toString(); }
    // In runCommands they are several lines, whose editor is inside.
    static void arguments(const QString& json)
    {
        auto* editor = field("ShortcutArguments")->property("editor").value<QQuickItem*>();
        type(editor ? editor : field("ShortcutArguments"), json);
    }
    static bool accept()
    {
        auto* window = dialog();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(field("DialogAccept")));
        return QTest::qWaitFor([] { return !dialog(); });
    }
    void run(const QVector<CommandBinding>& bindings) const
    {
        for (const auto& binding : bindings) {
            auto context = manager->context(window);
            context.args = binding.args;
            QVERIFY(manager->executeInContext(QStringLiteral("runCommands"), context));
        }
    }
};

const QString runCommands = QStringLiteral("runCommands");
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
    void aCommandGoesBackToItsDefault();
    void theSelectedLineIsTheSameWhateverIsShown();
    void runCommandsBindingsKeepTheirOwnSteps();
    void sharedKeysAreToldAndMarked();
    void chosenShortcutsGoBeforeOtherPrograms();
    void recordedKeysSearchWithoutRunningOrEditing();
    void aDraftSurvivesAnOutsideChangeAndCannotOverwriteIt();
    void tableColumnsAndSortSurviveLayoutRestore();
    void corruptShortcutsTableFallsBackToDefaults();
};

// After a combination, plain letters, digits and Tab continue the sequence
// rather than move the focus; the new binding joins the existing one.
void ShortcutSettingsTest::aSequenceContinuesWithPlainLettersDigitsAndTab()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    const auto original = f.manager->commands().bindings(id);
    f.show(id);
    f.select(0);
    auto* dialog = f.openDialog("AddShortcut");
    QVERIFY(dialog);
    const ShortcutsFixture::Keys keys{{Qt::Key_K, Qt::ControlModifier | Qt::AltModifier}, {Qt::Key_G, Qt::NoModifier}, {Qt::Key_7, Qt::NoModifier}, {Qt::Key_Tab, Qt::NoModifier}};
    f.press(dialog, keys);
    QCOMPARE(f.recorded(), QStringLiteral("Ctrl+Alt+K, G, 7, Tab"));
    QVERIFY(f.field("ShortcutKeys")->hasActiveFocus());
    // Four strokes are a whole sequence; the next starts anew, and Backspace
    // clears it where none has begun.
    QTest::keyClick(dialog, Qt::Key_Delete);
    QCOMPARE(f.recorded(), QStringLiteral("Del"));
    f.field("ShortcutWhen")->forceActiveFocus();
    f.field("ShortcutKeys")->forceActiveFocus();
    QTest::keyClick(dialog, Qt::Key_Backspace);
    QCOMPARE(f.recorded(), QString());
    QVERIFY(!f.field("DialogAccept")->isEnabled());
    // Without a sequence begun Tab goes on to the next field and back.
    QTest::keyClick(dialog, Qt::Key_Tab);
    QVERIFY(f.field("ShortcutWhen")->hasActiveFocus());
    QTest::keyClick(dialog, Qt::Key_Backtab, Qt::ShiftModifier);
    f.press(dialog, keys);
    // Enter accepts, but is a key like any other together with Ctrl.
    QTest::keyClick(dialog, Qt::Key_Return, Qt::ControlModifier);
    QCOMPARE(f.recorded(), QStringLiteral("Ctrl+Return"));
    f.press(dialog, {{Qt::Key_Backspace, Qt::NoModifier}});
    QVERIFY(f.dialog());
    f.press(dialog, {{Qt::Key_Escape, Qt::NoModifier}});
    QTRY_VERIFY(!f.dialog());
    QCOMPARE(f.manager->commands().bindings(id), original);

    dialog = f.openDialog("AddShortcut");
    QVERIFY(dialog);
    f.press(dialog, keys);
    f.press(dialog, {{Qt::Key_Return, Qt::NoModifier}});
    QTRY_COMPARE(f.manager->commands().bindings(id).size(), original.size() + 1);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().sequence, QKeySequence(QStringLiteral("Ctrl+Alt+K, G, 7, Tab")));
}

// A second binding takes its own keys, condition and arguments; editing or
// removing it leaves the first, and the command's shortcut is the first again.
void ShortcutSettingsTest::bindingsAreAddedEditedAndRemovedOnTheirOwn()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    const auto original = f.manager->commands().bindings(id);
    QCOMPARE(original.size(), 1);
    f.show(id);
    f.select(0);
    auto* dialog = f.openDialog("AddShortcut");
    QVERIFY(dialog);
    f.press(dialog, {F10});
    f.type(f.field("ShortcutWhen"), QStringLiteral("tabCount>1"));
    f.arguments(QStringLiteral(R"({"source":"secondary","count":2})"));
    QVERIFY(f.accept());
    QTRY_COMPARE(f.manager->commands().bindings(id).size(), 2);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().args.value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(f.manager->commands().bindings(id).last().when, QStringLiteral("tabCount > 1"));

    // The new line is the selected one, ready to be changed again.
    QCOMPARE(f.count(), 2);
    dialog = f.openDialog("EditShortcut");
    QVERIFY(dialog);
    QCOMPARE(f.recorded(), QStringLiteral("Ctrl+Alt+F10"));
    f.press(dialog, {F11});
    QVERIFY(f.accept());
    QTRY_COMPARE(f.manager->commands().bindings(id).last().sequence, QKeySequence(QStringLiteral("Ctrl+Alt+F11")));
    QCOMPARE(f.manager->commands().bindings(id).size(), 2);
    QCOMPARE(f.manager->commands().bindings(id).first(), original.first());
    QCOMPARE(f.manager->commands().bindings(id).last().args.value(QStringLiteral("count")).toInt(), 2);
    f.click(f.item("RemoveShortcut"));
    QTRY_COMPARE(f.manager->commands().bindings(id), original);
    QCOMPARE(f.manager->commands().find(id)->shortcut, original.first().sequence);
    QTRY_COMPARE(f.count(), 1);
}

// Without its last binding a command keeps a line, which says that it was
// changed and from which the default can be had again.
void ShortcutSettingsTest::aCommandGoesBackToItsDefault()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    const auto original = f.manager->commands().bindings(id);
    f.show(id);
    f.select(0);
    QVERIFY(!f.line(0, "changed").toBool());
    QTest::keyClick(f.view, Qt::Key_Delete);
    QTRY_VERIFY(f.manager->commands().bindings(id).isEmpty());
    QTRY_VERIFY(!f.line(0, "bound").toBool());
    QCOMPARE(f.count(), 1);
    QVERIFY(f.line(0, "changed").toBool());
    QCOMPARE(f.item("ShortcutTable")->property("currentIndex").toInt(), 0);

    QTest::keyClick(f.view, Qt::Key_Menu);
    QQuickWindow* menu = nullptr;
    QTRY_VERIFY((menu = popup(f.view)));
    f.click(menu, "ResetShortcutItem");
    QTRY_COMPARE(f.manager->commands().bindings(id), original);
    QTRY_VERIFY(!f.line(0, "changed").toBool());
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
    f.show(runCommands);
    for (const auto& [keys, steps] : {std::pair{F10, QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"A1"}},{"command":"test.step","args":{"value":"A2"}}]})")},
                                      std::pair{F11, QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"B1"}}]})")}}) {
        const auto before = f.manager->commands().bindings(runCommands).size();
        f.select(0);
        auto* dialog = f.openDialog("AddShortcut");
        QVERIFY(dialog);
        f.press(dialog, {keys});
        f.arguments(steps);
        QVERIFY(f.accept());
        QTRY_COMPARE(f.manager->commands().bindings(runCommands).size(), before + 1);
    }
    const auto original = f.manager->commands().bindings(runCommands);
    QCOMPARE(f.count(), 2);
    f.run(original);
    QCOMPARE(events, QStringList({"A1", "A2", "B1"}));
    f.select(0);
    QVERIFY(f.openDialog("EditShortcut"));
    QCOMPARE(f.recorded(), QStringLiteral("Ctrl+Alt+F10"));
    f.arguments(QStringLiteral(R"({"commands":[{"command":"test.step","args":{"value":"edited A"}}]})"));
    QVERIFY(f.accept());
    QTRY_VERIFY(f.manager->commands().bindings(runCommands).first().args != original.first().args);
    const auto edited = f.manager->commands().bindings(runCommands);
    QCOMPARE(edited.size(), 2);
    QCOMPARE(edited.first().sequence, original.first().sequence);
    QCOMPARE(edited.last(), original.last());
    events.clear();
    f.run(edited);
    QCOMPARE(events, QStringList({"edited A", "B1"}));
    f.click(f.item("RemoveShortcut"));
    QTRY_COMPARE(f.manager->commands().bindings(runCommands), (QVector<CommandBinding>{original.last()}));
    QTRY_COMPARE(f.count(), 1);
}

// Keys that another command has under the same condition are told before they
// are stored, and both lines are marked afterwards.
void ShortcutSettingsTest::sharedKeysAreToldAndMarked()
{
    ShortcutsFixture f;
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(f.manager->commands().add({QStringLiteral("test.taken"), QStringLiteral("Taken"), {}, QKeySequence(QStringLiteral("Ctrl+Alt+F10")), {}, run}));
    QVERIFY(f.manager->commands().add({QStringLiteral("test.free"), QStringLiteral("Free"), {}, {}, {}, run}));
    QVERIFY(f.open());
    f.show(QStringLiteral("test.free"));
    f.select(0);
    auto* dialog = f.openDialog("AddShortcut");
    QVERIFY(dialog);
    f.press(dialog, {F10});
    QTRY_VERIFY(f.field("DialogProblem")->property("text").toString().contains(QStringLiteral("Taken")));
    QVERIFY(f.accept());

    f.select(0);
    QTest::keyClick(f.view, Qt::Key_Menu);
    QQuickWindow* menu = nullptr;
    QTRY_VERIFY((menu = popup(f.view)));
    f.click(menu, "SameShortcutItem");
    QTRY_COMPARE(f.count(), 2);
    for (int row : {0, 1}) QVERIFY(f.line(row, "clash").toBool());
}

void ShortcutSettingsTest::chosenShortcutsGoBeforeOtherPrograms()
{
    ShortcutsFixture f;
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(f.manager->commands().add({QStringLiteral("test.one"), QStringLiteral("One"), {}, QKeySequence(QStringLiteral("Ctrl+Alt+F10")), {}, run}));
    QVERIFY(f.manager->commands().add({QStringLiteral("test.function"), QStringLiteral("Function"), {}, QKeySequence(QStringLiteral("F10")), {}, run}));
    QVERIFY(f.open());
    const auto priority = [&](const char* command) {
        f.show(QLatin1String(command));
        return f.line(0, "priority").toBool();
    };
    // All of them do, but not a function key alone.
    QVERIFY(priority("test.one"));
    QVERIFY(!priority("test.function"));
    QVERIFY(f.manager->settings().setValue(QStringLiteral("keyboard.beforeOtherPrograms"), QStringLiteral("none")));
    QVERIFY(!priority("test.one"));

    // Only those chosen, whatever keys they have.
    QVERIFY(f.manager->settings().setValue(QStringLiteral("keyboard.beforeOtherPrograms"), QStringLiteral("chosen")));
    for (const bool chosen : {true, false}) {
        QCOMPARE(priority("test.function"), !chosen);
        f.select(0);
        QTest::keyClick(f.view, Qt::Key_Menu);
        QQuickWindow* menu = nullptr;
        QTRY_VERIFY((menu = popup(f.view)));
        f.click(menu, "ShortcutPriorityItem");
        QTRY_COMPARE(f.line(0, "priority").toBool(), chosen);
        QTRY_VERIFY(!popup(f.view));
        QVERIFY(!priority("test.one"));
    }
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
    QTRY_COMPARE(f.count(), 2);
    QTest::keyClick(f.view, F11.first, F11.second);
    QTRY_COMPARE(f.count(), 1);
    QCOMPARE(f.line(0, "command").toString(), QStringLiteral("test.recorded"));
    f.click(record);
    QTRY_VERIFY(!capture->isVisible());
    QTRY_VERIFY(f.item("ShortcutSearch")->hasActiveFocus());
    QCOMPARE(f.count(), 1);
    f.click(record);
    QTRY_VERIFY(capture->hasActiveFocus());
    QCOMPARE(capture->property("sequence").toString(), QString());
    QTest::keyClick(f.view, F10.first, F10.second);
    QTest::keyClick(f.view, Qt::Key_G);
    QTest::keyClick(f.view, Qt::Key_7);
    QTRY_COMPARE(f.count(), 1);
    QCOMPARE(f.line(0, "command").toString(), QStringLiteral("test.longer"));
    QCOMPARE(executions, 0);
    auto* search = f.item("ShortcutSearch");
    search->forceActiveFocus();
    QTRY_VERIFY(search->hasActiveFocus());
    capture->forceActiveFocus();
    QTRY_VERIFY(capture->hasActiveFocus());
    QTest::keyClick(f.view, Qt::Key_Backspace);
    QCOMPARE(capture->property("sequence").toString(), QString());
    QCOMPARE(search->property("text").toString(), QString());
    QTRY_VERIFY(f.count() > 3);
    QCOMPARE(executions, 0);
    QCOMPARE(f.manager->commands().bindings(QStringLiteral("test.recorded")), original);
}

// What the buttons and keys are for is the binding that was selected, wherever
// it is, and nothing while it is not shown.
void ShortcutSettingsTest::theSelectedLineIsTheSameWhateverIsShown()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    auto* table = f.item("ShortcutTable");
    const auto selected = [&] { return table->property("currentIndex").toInt(); };
    auto* rows = namedItem(table, QStringLiteral("TableRows"));
    rows->forceActiveFocus();
    QTest::keyClick(f.view, Qt::Key_End);
    QCOMPARE(selected(), f.count() - 1);
    const auto command = f.line(selected(), "command");
    f.show(QStringLiteral("workspace.closeTab"));
    QTRY_COMPARE(f.count(), 1);
    QCOMPARE(selected(), -1);
    QVERIFY(!f.item("EditShortcut")->isEnabled());
    rows->forceActiveFocus();
    QTest::keyClick(f.view, Qt::Key_Return);
    QTest::keyClick(f.view, Qt::Key_Delete);
    QVERIFY(!f.dialog());
    QCOMPARE(f.manager->commands().bindings(QStringLiteral("workspace.closeTab")).size(), 1);
    f.type(f.item("ShortcutSearch"), {});
    QTRY_VERIFY(f.count() > 3);
    QVERIFY(selected() >= 0);
    QCOMPARE(f.line(selected(), "command"), command);
}

// Keys being recorded stay when the binding changes elsewhere, and cannot
// replace it.
void ShortcutSettingsTest::aDraftSurvivesAnOutsideChangeAndCannotOverwriteIt()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const QString id = QStringLiteral("workspace.closeTab");
    f.show(id);
    f.select(0);
    auto* dialog = f.openDialog("EditShortcut");
    QVERIFY(dialog);
    f.press(dialog, {F11});
    const QKeySequence outside(QStringLiteral("Ctrl+Alt+F9"));
    QVERIFY(f.manager->commands().setShortcut(id, outside));
    f.press(dialog, {{Qt::Key_Return, Qt::NoModifier}});
    QVERIFY(f.dialog());
    QCOMPARE(f.recorded(), QStringLiteral("Ctrl+Alt+F11"));
    QVERIFY(!f.field("DialogProblem")->property("text").toString().isEmpty());
    f.press(dialog, {{Qt::Key_Escape, Qt::NoModifier}});
    QTRY_VERIFY(!f.dialog());
    QCOMPARE(f.manager->commands().bindings(id).first().sequence, outside);
    QTRY_COMPARE(f.line(0, "shortcut").toString(), outside.toString(QKeySequence::NativeText));
}

// Prevents the shortcuts table from forgetting column visibility, order, widths
// or sort order across closing/reopening and layout persistence, or letting two
// open Shortcuts pages diverge or overwrite each other.
void ShortcutSettingsTest::tableColumnsAndSortSurviveLayoutRestore()
{
    ShortcutsFixture f;
    QVERIFY(f.open());
    const TabId firstTab = f.manager->context(f.window).tab;
    const TabId secondTab = f.manager->addTab(f.window, {QStringLiteral("Shortcuts 2"), QStringLiteral("window_system.shortcuts"), {}});
    QVERIFY(f.manager->activateTab(firstTab));
    QQuickItem* secondPage = nullptr;
    QTRY_VERIFY((secondPage = f.workspace->content(f.manager->model().panes(secondTab).first())));
    QObject* firstModel = f.page->property("page").value<QObject*>();
    QObject* secondModel = secondPage->property("page").value<QObject*>();
    QVERIFY(firstModel && secondModel);

    // 1. Real header drag: drag When before Shortcut in tab 1.
    QQuickItem* whenHeading = nullptr;
    QQuickItem* shortcutHeading = nullptr;
    QTRY_VERIFY((whenHeading = namedItem(f.page, QStringLiteral("TableHeading/when")))
                && (shortcutHeading = namedItem(f.page, QStringLiteral("TableHeading/shortcut")))
                && whenHeading->width() > 0 && shortcutHeading->width() > 0);
    const QPoint fromWhen = centre(whenHeading);
    const QPoint overShortcut = centre(shortcutHeading);
    QTest::mousePress(f.view, Qt::LeftButton, Qt::NoModifier, fromWhen);
    QTest::mouseMove(f.view, (fromWhen + overShortcut) / 2);
    QTest::mouseMove(f.view, overShortcut);
    QTest::mouseRelease(f.view, Qt::LeftButton, Qt::NoModifier, overShortcut);
    QTRY_VERIFY(namedItem(f.page, QStringLiteral("TableHeading/when"))->x()
                < namedItem(f.page, QStringLiteral("TableHeading/shortcut"))->x());

    // 2. Real divider drag: widen When by 50px in tab 1.
    const double whenBefore = namedItem(f.page, QStringLiteral("TableHeading/when"))->width();
    QQuickItem* divider = nullptr;
    QTRY_VERIFY((divider = namedItem(f.page, QStringLiteral("TableLine/shortcut"))) && divider->width() > 0);
    const QPoint divStart = centre(divider);
    QTest::mousePress(f.view, Qt::LeftButton, Qt::NoModifier, divStart);
    QTest::mouseMove(f.view, divStart + QPoint(50, 0));
    QTest::mouseRelease(f.view, Qt::LeftButton, Qt::NoModifier, divStart + QPoint(50, 0));
    QTRY_VERIFY(namedItem(f.page, QStringLiteral("TableHeading/when"))->width() >= whenBefore + 40.0);
    const double resizedWhen = namedItem(f.page, QStringLiteral("TableHeading/when"))->width();

    // 3. Real header context menu: hide Source in tab 1.
    QQuickItem* sourceHeading = namedItem(f.page, QStringLiteral("TableHeading/source"));
    QVERIFY(sourceHeading && sourceHeading->width() > 0);
    auto* headerMenu = f.item("ShortcutTable")->findChild<QObject*>(QStringLiteral("TableHeaderMenu"));
    QVERIFY(headerMenu);
    QTest::mouseClick(f.view, Qt::RightButton, Qt::NoModifier, centre(sourceHeading));
    QTRY_VERIFY(headerMenu->property("opened").toBool());
    auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
    QQuickItem* sourceItem = namedItem(menuContent, QStringLiteral("TableColumnItem/source"));
    QTRY_VERIFY(sourceItem && sourceItem->window() && sourceItem->width() > 0 && sourceItem->height() > 0);
    QVERIFY(QTest::qWaitForWindowExposed(sourceItem->window()));
    QTest::mouseClick(sourceItem->window(), Qt::LeftButton, Qt::NoModifier,
                      sourceItem->mapToScene(sourceItem->boundingRect().center()).toPoint());
    QTRY_VERIFY(!namedItem(f.page, QStringLiteral("TableHeading/source")));

    // 4. Switch to tab 2: column edits synced live, and sorting in tab 2 syncs back to tab 1 without losing columns.
    QVERIFY(f.manager->activateTab(secondTab));
    QTRY_VERIFY(!namedItem(secondPage, QStringLiteral("TableHeading/source")));
    QTRY_VERIFY(namedItem(secondPage, QStringLiteral("TableHeading/when"))->x()
                < namedItem(secondPage, QStringLiteral("TableHeading/shortcut"))->x());
    QVERIFY(QMetaObject::invokeMethod(secondModel, "sort", Q_ARG(QString, QStringLiteral("title")), Q_ARG(bool, true)));
    QCOMPARE(firstModel->property("sortRole").toString(), QStringLiteral("title"));
    QCOMPARE(firstModel->property("sortDescending").toBool(), true);
    const QJsonObject snapshot = f.manager->saveLayout();

    // 5. Restore into a fresh manager and verify order, non-first width, hidden column, and sort.
    WindowManager restored;
    QuickWorkspace workspace(restored);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot).ok);
    const WindowId win = restored.model().windowOrder().first();
    QVERIFY(restored.execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, win));
    QQuickWindow* view = nullptr;
    QTRY_VERIFY((view = workspace.window(win)));
    QQuickItem* page = nullptr;
    QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("ShortcutsPage"))) && page->width() > 0);
    QObject* restoredModel = page->property("page").value<QObject*>();
    QVERIFY(restoredModel);
    QCOMPARE(restoredModel->property("sortRole").toString(), QStringLiteral("title"));
    QCOMPARE(restoredModel->property("sortDescending").toBool(), true);
    QTRY_VERIFY(!namedItem(page, QStringLiteral("TableHeading/source")));
    QQuickItem* restoredWhen = nullptr;
    QQuickItem* restoredShortcut = nullptr;
    QTRY_VERIFY((restoredWhen = namedItem(page, QStringLiteral("TableHeading/when")))
                && (restoredShortcut = namedItem(page, QStringLiteral("TableHeading/shortcut")))
                && restoredWhen->x() < restoredShortcut->x()
                && qAbs(restoredWhen->width() - resizedWhen) < 2.0);
}

// Prevents corrupt shortcutsTable data (non-object, unknown sort role, bad
// column widths/roles) from failing layout restore or crashing the page.
void ShortcutSettingsTest::corruptShortcutsTableFallsBackToDefaults()
{
    WindowManager source;
    const WindowId sourceWin = source.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(900, 600)});
    source.addTab(sourceWin, {QStringLiteral("Content")});
    QJsonObject snapshot = source.saveLayout();
    snapshot.insert(QStringLiteral("shortcutsTable"), QJsonObject{
        {QStringLiteral("sortRole"), QStringLiteral("removedColumn")},
        {QStringLiteral("sortDescending"), true},
        {QStringLiteral("columns"), QJsonArray{
            QJsonObject{{QStringLiteral("role"), QStringLiteral("constructor")}, {QStringLiteral("width"), 100}},
            QJsonObject{{QStringLiteral("role"), QStringLiteral("shortcut")}, {QStringLiteral("width"), 999999}},
        }},
    });

    WindowManager restored;
    QuickWorkspace workspace(restored);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot).ok);
    const WindowId win = restored.model().windowOrder().first();
    QVERIFY(restored.execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, win));
    QQuickWindow* view = nullptr;
    QTRY_VERIFY((view = workspace.window(win)));
    QQuickItem* page = nullptr;
    QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("ShortcutsPage"))) && page->width() > 0);
    QObject* model = page->property("page").value<QObject*>();
    QVERIFY(model);
    QCOMPARE(model->property("sortRole").toString(), QStringLiteral("shortcut"));
    QCOMPARE(model->property("sortDescending").toBool(), false);
    QQuickItem* shortcutHeading = namedItem(page, QStringLiteral("TableHeading/shortcut"));
    QVERIFY(shortcutHeading && shortcutHeading->width() < 4000.0);
}

WINDOW_SYSTEM_TEST_MAIN(ShortcutSettingsTest, "shortcut-settings", Gui)
#include "shortcut_settings_test.moc"
