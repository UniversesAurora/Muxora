// SPDX-License-Identifier: MIT
// View commands in the Quick workspace: the full screen and zen keys with
// their chord and Esc, the visibility keys, moving a toolbar through its
// command and its choice menus, and the room the bottom toolbar and hidden
// chrome leave to the dock.
#include "chrome/strip_layout.hpp"
#include "commands/menu_description.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick_toolbar_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QJsonArray>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>
#include <utility>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

// Content that takes the text it is typed, to show no command key reaches it.
class Editor final : public QQuickItem {
public:
    Editor() { setFlag(ItemAcceptsInputMethod); setActiveFocusOnTab(true); }
    QString text;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->text().isEmpty() || !event->text().front().isPrint()) return event->ignore();
        text += event->text();
        event->accept();
    }
};

struct Target {
    WindowId window;
    TabId tab;
    PaneId pane;
};

struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    Target first;

    Fixture()
    {
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new Editor; });
        first = add();
    }
    ~Fixture() { workspace.reset(); }
    // A window whose tab is split, with the keys going to its first pane.
    Target add()
    {
        Target target;
        target.window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("View"), QSize(900, 600)});
        target.tab = manager->addTab(target.window, {QStringLiteral("Keyboard target")});
        target.pane = manager->model().tab(target.tab)->activePane;
        manager->splitPane(target.tab, target.pane, Placement::Right);
        manager->focusPane(target.tab, target.pane);
        return target;
    }
    QQuickWindow* view(WindowId window) const { return workspace->window(window); }
    Editor* editor(PaneId pane) const { return static_cast<Editor*>(workspace->content(pane)); }
    bool focus(const Target& target) const
    {
        QQuickWindow* shown = nullptr;
        if (!QTest::qWaitFor([&] { return (shown = view(target.window)) && editor(target.pane); })) return false;
        shown->requestActivate();
        if (!QTest::qWaitForWindowActive(shown)) return false;
        editor(target.pane)->forceActiveFocus();
        return QTest::qWaitFor([&] { return editor(target.pane)->hasActiveFocus(); });
    }
};

bool fullScreen(QQuickWindow* view) { return view->windowStates() & Qt::WindowFullScreen; }

void modeRows()
{
    QTest::addColumn<ViewMode>("mode"); QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
    QTest::newRow("F11-window") << ViewMode::WindowFullscreen << Qt::KeyboardModifiers(Qt::NoModifier);
    QTest::newRow("CtrlShiftF11-group") << ViewMode::GroupFullscreen << Qt::KeyboardModifiers(Qt::ControlModifier | Qt::ShiftModifier);
    QTest::newRow("ShiftF11-pane") << ViewMode::PaneFullscreen << Qt::KeyboardModifiers(Qt::ShiftModifier);
}

QString modeCommand(ViewMode mode)
{
    return mode == ViewMode::GroupFullscreen ? "window.fullscreen.group"
        : mode == ViewMode::PaneFullscreen ? "window.fullscreen.pane" : "window.fullscreen.toggle";
}

bool shown(const BarVisibility& bars, WindowBar bar)
{
    switch (bar) {
    case WindowBar::Toolbars: return bars.toolbars;
    case WindowBar::StatusBar: return bars.statusBar;
    case WindowBar::TabBars: return bars.tabBars;
    case WindowBar::SideBars: return bars.sideBars;
    }
    return false;
}

void setPreferences(WindowManager& manager, WindowId window, const BarVisibility& bars)
{
    manager.setToolbarsVisible(window, bars.toolbars); manager.setStatusBarVisible(window, bars.statusBar);
    manager.setTabBarsVisible(window, bars.tabBars); manager.setSideBarsVisible(window, bars.sideBars);
}

// The command's row in the window's application menu, as its menu bar shows it.
std::optional<CommandActionDescription> menuAction(WindowManager& manager, WindowId window, const QString& id)
{
    const auto find = [&](auto&& self, const QVector<MenuItemDescription>& items) -> std::optional<CommandActionDescription> {
        for (const auto& item : items) {
            if (item.commandId == id) return item.action;
            if (auto found = self(self, item.children)) return found;
        }
        return std::nullopt;
    };
    return find(find, describeApplicationMenu(CommandMenuSurface::Application, &manager, window));
}

bool anyPopup()
{
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->type() == Qt::Popup && window->isVisible()) return true;
    return false;
}

// Moves the keyboard to the menu's row named `id`, from its first row.
bool highlight(QQuickWindow* menu, const QString& id)
{
    QQuickItem* row = nullptr;
    if (!QTest::qWaitForWindowExposed(menu)
        || !QTest::qWaitFor([&] { return (row = namedItem(menu->contentItem(), id)); })) return false;
    QTest::keyClick(menu, Qt::Key_Home);
    for (int step = 0; step < 20 && !row->property("highlighted").toBool(); ++step) QTest::keyClick(menu, Qt::Key_Down);
    return row->property("highlighted").toBool();
}

QJsonObject savedStrips(WindowManager& manager)
{
    return manager.saveLayout().value("windows").toArray().first().toObject().value("strips").toObject();
}

// An area's rows of strips, as saved.
QVector<QStringList> savedRows(WindowManager& manager, ToolbarArea area)
{
    QVector<QStringList> result;
    for (const auto& row : savedStrips(manager).value(area == ToolbarArea::Top ? "top" : "bottom").toArray()) {
        QStringList ids;
        for (const auto& id : row.toArray()) ids.append(id.toString());
        result.append(ids);
    }
    return result;
}

// Where the item's top or bottom edge lies in its window.
int edge(const QQuickItem* item, bool bottom)
{
    const auto rect = item->mapRectToScene(item->boundingRect());
    return qRound(bottom ? rect.bottom() : rect.top());
}

} // namespace

class ViewCommandsTest final : public QObject {
    Q_OBJECT
private slots:
    void init() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    // Each F11 key enters its full screen and leaves it again. In full
    // screen, Esc after Ctrl+K only ends the chord; zen hides every bar and
    // keeps the preferences, and Esc leaves both. From normal, the zen chord
    // starts the full screen the settings choose. No key reaches the content
    // or changes the layout.
    void viewKeysEnterAndLeaveEachFullscreenScope_data() { modeRows(); }
    void viewKeysEnterAndLeaveEachFullscreenScope()
    {
        QFETCH(ViewMode, mode); QFETCH(Qt::KeyboardModifiers, modifiers);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const QPointer<Editor> editor = f.editor(f.first.pane);
        const auto* command = manager.commands().find(modeCommand(mode)); QVERIFY(command);
        QCOMPARE(command->shortcut, QKeySequence(QKeyCombination(modifiers, Qt::Key_F11)));
        setPreferences(manager, window, {false, true, false, true});
        const auto preferred = manager.preferredBarVisibility(window);
        const auto model = manager.model().toJson();

        QTest::keyClick(view, Qt::Key_F11, modifiers);
        QTRY_COMPARE(manager.viewMode(window), mode); QTRY_VERIFY(fullScreen(view));
        QCOMPARE(manager.model().toJson(), model);
        QTest::keyClick(view, Qt::Key_F11, modifiers);
        QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal); QTRY_VERIFY(!fullScreen(view));

        QTest::keyClick(view, Qt::Key_F11, modifiers);
        QTRY_COMPARE(manager.viewMode(window), mode);
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Escape);
        QCOMPARE(manager.viewMode(window), mode); QVERIFY(!manager.zenMode(window));
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier);
        QVERIFY(!manager.zenMode(window));
        QTest::keyClick(view, Qt::Key_Z);
        QTRY_VERIFY(manager.zenMode(window));
        QCOMPARE(manager.barVisibility(window), (BarVisibility{false, false, false, false}));
        QCOMPARE(manager.preferredBarVisibility(window), preferred);
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal); QTRY_VERIFY(!fullScreen(view));
        QVERIFY(!manager.zenMode(window)); QCOMPARE(manager.barVisibility(window), preferred);

        auto behavior = manager.behavior(); behavior.zenFullscreenMode = mode; manager.setBehavior(behavior);
        QVERIFY(menuAction(manager, window, "window.zen.toggle")->enabled);
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier); QTest::keyClick(view, Qt::Key_Z);
        QTRY_VERIFY(manager.zenMode(window)); QCOMPARE(manager.viewMode(window), mode);
        QTRY_VERIFY(fullScreen(view));
        QCOMPARE(manager.barVisibility(window), (BarVisibility{false, false, false, false}));
        QCOMPARE(manager.preferredBarVisibility(window), preferred);
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier); QTest::keyClick(view, Qt::Key_Z);
        QTRY_VERIFY(!manager.zenMode(window)); QCOMPARE(manager.viewMode(window), mode);
        QCOMPARE(manager.barVisibility(window), preferred);
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal); QTRY_VERIFY(!fullScreen(view));

        QCOMPARE(manager.model().toJson(), model);
        QCOMPARE(f.editor(f.first.pane), editor.data());
        QCOMPARE(editor->text, QString());
        QVERIFY(editor->hasActiveFocus());
    }

    // Each visibility key changes its bar in its own window only, in normal
    // view and in full screen alike, and the change outlasts the full screen.
    void visibilityKeysChangeOnlyTheirOwnWindow()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        const auto other = f.add();
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const auto otherPreferences = manager.preferredBarVisibility(other.window);
        for (const auto& [key, bar] : {std::pair{Qt::Key_H, WindowBar::Toolbars}, std::pair{Qt::Key_S, WindowBar::StatusBar},
                                       std::pair{Qt::Key_T, WindowBar::TabBars}, std::pair{Qt::Key_B, WindowBar::SideBars}}) {
            QTest::keyClick(view, key, Qt::ControlModifier | Qt::AltModifier);
            QTRY_VERIFY(!shown(manager.barVisibility(window), bar));
            // One bar goes through full screen; the others would only repeat it.
            const bool fullscreen = bar == WindowBar::Toolbars;
            if (fullscreen) {
                QTest::keyClick(view, Qt::Key_F11);
                QTRY_VERIFY(fullScreen(view));
                QVERIFY(!shown(manager.barVisibility(window), bar));
            }
            QTest::keyClick(view, key, Qt::ControlModifier | Qt::AltModifier);
            QTRY_VERIFY(shown(manager.barVisibility(window), bar));
            if (fullscreen) {
                QTest::keyClick(view, Qt::Key_Escape);
                QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal); QTRY_VERIFY(!fullScreen(view));
            }
            QVERIFY(shown(manager.barVisibility(window), bar));
            QCOMPARE(manager.preferredBarVisibility(other.window), otherPreferences);
        }
        QCOMPARE(f.editor(f.first.pane)->text, QString());
    }

    // The bottom strips — a toolbar, the status bar and the panels put away
    // there — share the bottom row. Hiding the toolbars leaves the status bar
    // and panels, and what is hidden gives its room to the dock.
    void bottomToolbarAndHiddenChromeLeaveNoGaps()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        const auto pinned = manager.addTab(window, {QStringLiteral("Pinned bottom")});
        QVERIFY(manager.moveTabToEdge(pinned, Edge::Bottom, true));
        const auto hidden = manager.addTab(window, {QStringLiteral("Put away")});
        QVERIFY(manager.moveTabToEdge(hidden, Edge::Bottom, false));
        QVERIFY(manager.activateTab(f.first.tab));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}, ToolbarArea::Bottom}));
        QTRY_VERIFY(stripItem(view, "test.bar") && stripItem(view, "status"));
        const auto* strips = toolbarsOf(view);
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const int gap = uiPixels(stripGap), row = gap + uiPixels(stripLineHeight);
        QTRY_VERIFY(stripItem(view, "test.bar")->shown() && stripItem(view, "status")->shown());
        QTRY_COMPARE(strips->bottomInset(), row);
        QTRY_COMPARE(edge(dock, false), edge(strips, false) + strips->topInset());
        QTRY_COMPARE(edge(dock, true), view->height() - strips->bottomInset());
        QTRY_VERIFY(!dock->edgeBarRects().value(Edge::Bottom).isEmpty());

        QVERIFY(manager.setToolbarsVisible(window, false));
        QTRY_VERIFY(!stripItem(view, "test.bar") || !stripItem(view, "test.bar")->shown());
        QVERIFY(stripItem(view, "status")->shown() && stripItem(view, "status")->isVisible());
        QTRY_VERIFY(!dock->edgeBarRects().value(Edge::Bottom).isEmpty());
        QTRY_COMPARE(edge(dock, true), view->height() - row);
        QVERIFY(manager.setSideBarsVisible(window, false));
        QVERIFY(stripItem(view, "status")->shown());
        QTRY_COMPARE(edge(dock, true), view->height() - row);
        QTRY_VERIFY(edge(dock, false) < row);
        QVERIFY(manager.setStatusBarVisible(window, false));
        QTRY_VERIFY(!stripItem(view, "status")->shown() && !stripItem(view, "status")->isVisible());
        QTRY_COMPARE(edge(dock, true), view->height());
        QVERIFY(manager.setStatusBarVisible(window, true));
        QTRY_VERIFY(stripItem(view, "status")->shown());
        QTRY_COMPARE(edge(dock, true), view->height() - row);
        QVERIFY(manager.setSideBarsVisible(window, true));
        QVERIFY(manager.setToolbarsVisible(window, true));
        QTRY_VERIFY(strips->isVisible());
        QTRY_COMPARE(edge(dock, false), edge(strips, false) + strips->topInset());
        QTRY_COMPARE(edge(dock, true), view->height() - strips->bottomInset());
    }

    // Moving strips across areas and onto new rows keeps the strip, its
    // settings and the content; every malformed argument changes nothing.
    void toolbarMoveKeepsIdentityAndRejectsInvalidArguments()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const QPointer<Editor> editor = f.editor(f.first.pane);
        QPointer<StripItem> strip;
        QTRY_VERIFY((strip = stripItem(view, "test.bar")));
        const auto move = [&](const QString& id, const QString& area, int row) {
            return manager.execute("window.toolbar.move", {{"strip", id}, {"area", area}, {"row", row}, {"index", 0}}, window);
        };
        QVERIFY(move("test.bar", "bottom", 0));
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom).value(0), (QStringList{"test.bar", "status", "panels-bottom"}));
        const auto settings = savedStrips(manager).value("strips").toObject().value("test.bar");
        QVERIFY(settings.isObject());
        QVERIFY(move("menu", "bottom", 0));
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom).value(0), (QStringList{"menu", "test.bar", "status", "panels-bottom"}));
        const int newTopRow = int(savedRows(manager, ToolbarArea::Top).size());
        QVERIFY(move("test.bar", "top", newTopRow));
        QVERIFY(move("menu", "top", newTopRow));
        QCOMPARE(savedRows(manager, ToolbarArea::Top).value(newTopRow), (QStringList{"menu", "test.bar"}));
        QCOMPARE(stripItem(view, "test.bar"), strip.data());
        QCOMPARE(savedStrips(manager).value("strips").toObject().value("test.bar"), settings);
        QCOMPARE(f.editor(f.first.pane), editor.data());

        const auto before = manager.saveLayout();
        const QVector<QVariantMap> invalid{
            {{"strip", "missing"}, {"area", "top"}}, {{"strip", "test.bar"}, {"area", "left"}},
            {{"strip", "test.bar"}, {"area", "bottom"}, {"row", -1}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 1.5}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", "invalid"}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", true}},
            {{"strip", "test.bar"}, {"area", "bottom"}, {"row", 100000}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 0}, {"index", -2}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 0}, {"index", 0.5}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 0}, {"index", "invalid"}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 0}, {"index", true}},
            {{"strip", "test.bar"}, {"area", "top"}, {"row", 0}, {"index", 100000}}};
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        for (const auto& args : invalid) {
            QVERIFY(!manager.execute("window.toolbar.move", args, window));
            QCOMPARE(manager.saveLayout(), before); QCOMPARE(changes.count(), 0);
        }
        QVERIFY(!anyPopup());
    }

    // From the keyboard, the move command's menus put a strip on an
    // existing bottom row or a new one; the strip and the content stay.
    void toolbarMoveMenusChooseExistingAndNewBottomRows_data()
    {
        QTest::addColumn<QString>("row");
        QTest::newRow("existing") << QStringLiteral("Bottom/Row 1");
        QTest::newRow("new") << QStringLiteral("Bottom/New row");
    }
    void toolbarMoveMenusChooseExistingAndNewBottomRows()
    {
        QFETCH(QString, row);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
        QVERIFY(manager.registerToolbar({"test.bottom", "Existing bottom", {"window.settings"}, ToolbarArea::Bottom, 0}));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const QPointer<Editor> editor = f.editor(f.first.pane);
        QPointer<StripItem> strip;
        QTRY_VERIFY((strip = stripItem(view, "test.bar")));
        QTRY_COMPARE(manager.toolbarState(window, "test.bottom")->area, ToolbarArea::Bottom);
        QVERIFY(manager.execute("window.toolbar.move", {}, window));
        QTRY_VERIFY(popup(view));
        // The next menu may lie where this one was in memory.
        const QPointer<QQuickWindow> strips = popup(view);
        QVERIFY(highlight(strips, QStringLiteral("Test")));
        QTest::keyClick(strips, Qt::Key_Return);
        QTRY_VERIFY(popup(view) && popup(view) != strips);
        auto* destinations = popup(view);
        QVERIFY(highlight(destinations, QStringLiteral("Bottom")));
        QTest::keyClick(destinations, Qt::Key_Right);
        QTRY_VERIFY(popup(destinations));
        auto* rows = popup(destinations);
        QVERIFY(highlight(rows, row));
        QTest::keyClick(rows, Qt::Key_Return);
        QTRY_COMPARE(manager.toolbarState(window, "test.bar")->area, ToolbarArea::Bottom);
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom),
            (row.endsWith(QStringLiteral("Row 1")) ? QVector<QStringList>{{"test.bottom", "status", "panels-bottom", "test.bar"}}
                                                   : QVector<QStringList>{{"test.bottom", "status", "panels-bottom"}, {"test.bar"}}));
        QCOMPARE(stripItem(view, "test.bar"), strip.data());
        QCOMPARE(f.editor(f.first.pane), editor.data());
        QTRY_VERIFY(!anyPopup());
    }

    // Esc in the second of the move command's menus closes them all and
    // leaves the layout as it was.
    void cancellingAToolbarMoveKeepsTheLayout()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const auto before = manager.saveLayout();
        QVERIFY(manager.execute("window.toolbar.move", {}, window));
        QTRY_VERIFY(popup(view));
        QPointer<QQuickWindow> menu = popup(view);
        QVERIFY(highlight(menu, QStringLiteral("Test")));
        QTest::keyClick(menu, Qt::Key_Return);
        QTRY_VERIFY(popup(view) && popup(view) != menu);
        menu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTRY_VERIFY(namedItem(menu->contentItem(), QStringLiteral("Bottom")));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!anyPopup());
        QCOMPARE(manager.saveLayout(), before);
    }

    // Closing the window, or deleting the workspace and its manager, while
    // either menu is open takes the menus with them.
    void toolbarMoveMenusEndWithTheirWindowOrManager_data()
    {
        QTest::addColumn<bool>("destination"); QTest::addColumn<bool>("destroy");
        QTest::newRow("close-strip") << false << false; QTest::newRow("destroy-destination") << true << true;
    }
    void toolbarMoveMenusEndWithTheirWindowOrManager()
    {
        QFETCH(bool, destination); QFETCH(bool, destroy);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
        QVERIFY(f.focus(f.first));
        const QPointer<QQuickWindow> view = f.view(window);
        QVERIFY(manager.execute("window.toolbar.move", destination ? QVariantMap{{"strip", "test.bar"}} : QVariantMap{}, window));
        QTRY_VERIFY(popup(view));
        QVERIFY(QTest::qWaitForWindowExposed(popup(view)));
        if (destroy) {
            const QPointer<WindowManager> owner = f.manager.get();
            f.workspace.reset(); f.manager.reset();
            QVERIFY(!owner);
        } else {
            QVERIFY(manager.requestCloseWindow(window));
            QVERIFY(!manager.model().window(window));
        }
        QTRY_VERIFY(!anyPopup());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!view);
    }
};

WINDOW_SYSTEM_TEST_MAIN(ViewCommandsTest, "view-commands", Gui)
#include "view_commands_test.moc"
