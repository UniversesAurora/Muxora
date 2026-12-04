// SPDX-License-Identifier: MIT
// View commands in the Quick workspace: the full screen and zen keys with
// their chord and Esc, the visibility keys, the View menu's state, moving a
// toolbar through its command and its choice menus, and the room the bottom
// toolbar and hidden chrome leave to the dock.
#include "commands/menu_description.hpp"
#include "quick/command_strip_host_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/status_bar_item.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QJsonArray>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include <memory>
#include <utility>

using namespace window_system;
using namespace quick_menu_test;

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
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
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
    for (const auto& row : savedStrips(manager).value(area == ToolbarArea::Top ? "rows" : "bottomRows").toArray()) {
        QStringList ids;
        for (const auto& id : row.toArray()) ids.append(id.toString());
        result.append(ids);
    }
    return result;
}

quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}

// Where the item's top or bottom edge lies in its window.
int edge(QQuickItem* item, bool bottom)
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
            QTest::keyClick(view, Qt::Key_F11);
            QTRY_VERIFY(fullScreen(view));
            QVERIFY(!shown(manager.barVisibility(window), bar));
            QTest::keyClick(view, key, Qt::ControlModifier | Qt::AltModifier);
            QTRY_VERIFY(shown(manager.barVisibility(window), bar));
            QTest::keyClick(view, Qt::Key_Escape);
            QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal); QTRY_VERIFY(!fullScreen(view));
            QVERIFY(shown(manager.barVisibility(window), bar));
            QCOMPARE(manager.preferredBarVisibility(other.window), otherPreferences);
        }
        QCOMPARE(f.editor(f.first.pane)->text, QString());
    }

    // The View menu checks the current full screen, zen and the four bars;
    // zen and Exit are offered in full screen, and a bar chosen in zen
    // leaves zen with the preferences and that bar shown.
    void viewMenuFollowsFullscreenZenAndTheFourBars()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        const auto item = [&](const QString& id) { return menuAction(manager, window, id).value_or(CommandActionDescription{}); };
        const auto checked = [&](const QString& id) { return item(id).checked.value_or(false); };
        const QStringList bars{"window.toolbars.toggle", "window.statusBar.toggle", "window.tabBars.toggle", "window.sideBars.toggle"};
        for (const auto& id : bars) { QVERIFY(item(id).checkable); QVERIFY(checked(id)); }
        QVERIFY(item("window.zen.toggle").enabled); QVERIFY(!checked("window.zen.toggle"));
        QVERIFY(!item("window.fullscreen.exit").enabled);
        setPreferences(manager, window, {false, true, false, true});
        for (const auto mode : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen}) {
            QVERIFY(manager.setViewMode(window, mode));
            for (const auto candidate : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen})
                QCOMPARE(checked(modeCommand(candidate)), mode == candidate);
            QVERIFY(item("window.zen.toggle").enabled); QVERIFY(item("window.fullscreen.exit").enabled);
        }
        QVERIFY(!checked(bars[0])); QVERIFY(checked(bars[1])); QVERIFY(!checked(bars[2])); QVERIFY(checked(bars[3]));
        QVERIFY(manager.setZenMode(window, true));
        QVERIFY(checked("window.zen.toggle"));
        for (const auto& id : bars) QVERIFY(!checked(id));
        QVERIFY(manager.execute(bars[0], {}, window));
        QVERIFY(!manager.zenMode(window));
        QCOMPARE(manager.barVisibility(window), (BarVisibility{true, true, false, true}));
        QVERIFY(checked(bars[0])); QVERIFY(checked(bars[1])); QVERIFY(!checked(bars[2])); QVERIFY(checked(bars[3]));
        QVERIFY(!checked("window.zen.toggle"));
    }

    // In normal view and in full screen, the bottom toolbar sits between the
    // dock and the status bar, below the bottom rail; hiding the toolbars
    // or the status bar gives their room to the dock.
    void bottomToolbarAndHiddenChromeLeaveNoGaps_data()
    {
        QTest::addColumn<bool>("fullscreen"); QTest::newRow("normal") << false; QTest::newRow("fullscreen") << true;
    }
    void bottomToolbarAndHiddenChromeLeaveNoGaps()
    {
        QFETCH(bool, fullscreen);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        const auto pinned = manager.addTab(window, {QStringLiteral("Pinned bottom")});
        QVERIFY(manager.moveTabToEdge(pinned, Edge::Bottom, true));
        const auto hidden = manager.addTab(window, {QStringLiteral("Bottom rail")});
        QVERIFY(manager.moveTabToEdge(hidden, Edge::Bottom, false));
        QVERIFY(manager.activateTab(f.first.tab));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        QVERIFY(manager.moveToolbar(window, "workspace", ToolbarArea::Bottom, 0, 0));
        if (fullscreen) {
            QVERIFY(manager.setViewMode(window, ViewMode::WindowFullscreen));
            QTRY_VERIFY(fullScreen(view));
        }
        auto* top = view->contentItem()->findChild<quick::CommandStripHostItem*>();
        auto* bottom = top ? top->bottomArea() : nullptr;
        auto* status = view->contentItem()->findChild<quick::StatusBarItem*>();
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(top && bottom && status && dock);
        QTRY_VERIFY(top->isVisible() && bottom->isVisible() && status->isVisible());
        QTRY_VERIFY(edge(bottom, true) > edge(bottom, false));
        QTRY_COMPARE(edge(top, true), edge(dock, false));
        QTRY_COMPARE(edge(dock, true), edge(bottom, false));
        QTRY_COMPARE(edge(bottom, true), edge(status, false));
        QTRY_COMPARE(edge(status, true), view->height());
        const auto rail = dock->edgeBarRects().value(Edge::Bottom);
        QVERIFY(!rail.isEmpty());
        QVERIFY(rail.bottom() < view->mapToGlobal(QPoint(0, edge(bottom, false))).y());

        QVERIFY(manager.setToolbarsVisible(window, false));
        QTRY_VERIFY(!top->isVisible() && !bottom->isVisible());
        QTRY_COMPARE(edge(dock, false), qRound(top->y()));
        QTRY_COMPARE(edge(dock, true), edge(status, false));
        QVERIFY(manager.setStatusBarVisible(window, false));
        QTRY_VERIFY(!status->isVisible());
        QTRY_COMPARE(edge(dock, true), view->height());
        QVERIFY(manager.setStatusBarVisible(window, true));
        QTRY_COMPARE(edge(dock, true), edge(status, false));
        QVERIFY(manager.setToolbarsVisible(window, true));
        QTRY_VERIFY(top->isVisible() && bottom->isVisible());
        QTRY_COMPARE(edge(top, true), edge(dock, false));
        QTRY_COMPARE(edge(dock, true), edge(bottom, false));
        QTRY_COMPARE(edge(bottom, true), edge(status, false));
    }

    // Moving strips across areas and onto new rows keeps the strip, its
    // settings and the content; every malformed argument changes nothing.
    void toolbarMoveKeepsIdentityAndRejectsInvalidArguments()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const QPointer<Editor> editor = f.editor(f.first.pane);
        QPointer<quick::CommandStripItem> strip;
        QTRY_VERIFY((strip = stripItem(view, "workspace")));
        const auto move = [&](const QString& id, const QString& area, int row) {
            return manager.execute("window.toolbar.move", {{"strip", id}, {"area", area}, {"row", row}, {"index", 0}}, window);
        };
        QVERIFY(move("workspace", "bottom", 0));
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom).value(0), QStringList{"workspace"});
        const auto settings = savedStrips(manager).value("strips").toObject().value("workspace");
        QVERIFY(settings.isObject());
        QVERIFY(move("menu", "bottom", 0));
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom).value(0), (QStringList{"menu", "workspace"}));
        const int newTopRow = int(savedRows(manager, ToolbarArea::Top).size());
        QVERIFY(move("workspace", "top", newTopRow));
        QVERIFY(move("menu", "top", newTopRow));
        QCOMPARE(savedRows(manager, ToolbarArea::Top).value(newTopRow), (QStringList{"menu", "workspace"}));
        QCOMPARE(stripItem(view, "workspace"), strip.data());
        QCOMPARE(savedStrips(manager).value("strips").toObject().value("workspace"), settings);
        QCOMPARE(f.editor(f.first.pane), editor.data());

        const auto before = manager.saveLayout();
        const QVector<QVariantMap> invalid{
            {{"strip", "missing"}, {"area", "top"}}, {{"strip", "workspace"}, {"area", "left"}},
            {{"strip", "workspace"}, {"area", "bottom"}, {"row", -1}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 1.5}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", "invalid"}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", true}},
            {{"strip", "workspace"}, {"area", "bottom"}, {"row", 100000}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 0}, {"index", -2}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 0}, {"index", 0.5}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 0}, {"index", "invalid"}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 0}, {"index", true}},
            {{"strip", "workspace"}, {"area", "top"}, {"row", 0}, {"index", 100000}}};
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
        QVERIFY(manager.registerToolbar({"test.bottom", "Existing bottom", {"window.settings"}, ToolbarArea::Bottom, 0}));
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const QPointer<Editor> editor = f.editor(f.first.pane);
        QPointer<quick::CommandStripItem> strip;
        QTRY_VERIFY((strip = stripItem(view, "workspace")));
        QTRY_COMPARE(manager.toolbarState(window, "test.bottom")->area, ToolbarArea::Bottom);
        QVERIFY(manager.execute("window.toolbar.move", {}, window));
        QTRY_VERIFY(popup(view));
        auto* strips = popup(view);
        QVERIFY(highlight(strips, QStringLiteral("Workspace")));
        QTest::keyClick(strips, Qt::Key_Return);
        QTRY_VERIFY(popup(view) && popup(view) != strips);
        auto* destinations = popup(view);
        QVERIFY(highlight(destinations, QStringLiteral("Bottom")));
        QTest::keyClick(destinations, Qt::Key_Right);
        QTRY_VERIFY(popup(destinations));
        auto* rows = popup(destinations);
        QVERIFY(highlight(rows, row));
        QTest::keyClick(rows, Qt::Key_Return);
        QTRY_COMPARE(manager.toolbarState(window, "workspace")->area, ToolbarArea::Bottom);
        QCOMPARE(savedRows(manager, ToolbarArea::Bottom),
            (row.endsWith(QStringLiteral("Row 1")) ? QVector<QStringList>{{"test.bottom", "workspace"}}
                                                   : QVector<QStringList>{{"test.bottom"}, {"workspace"}}));
        QCOMPARE(stripItem(view, "workspace"), strip.data());
        QCOMPARE(f.editor(f.first.pane), editor.data());
        QTRY_VERIFY(!anyPopup());
    }

    // Esc in either of the move command's menus closes them all and leaves
    // the layout as it was.
    void toolbarMoveCancelledInEitherMenuKeepsTheLayout_data()
    {
        QTest::addColumn<bool>("destination");
        QTest::newRow("strip") << false; QTest::newRow("destination") << true;
    }
    void toolbarMoveCancelledInEitherMenuKeepsTheLayout()
    {
        QFETCH(bool, destination);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(f.focus(f.first));
        auto* view = f.view(window);
        const auto before = manager.saveLayout();
        QVERIFY(manager.execute("window.toolbar.move", {}, window));
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view);
        if (destination) {
            QVERIFY(highlight(menu, QStringLiteral("Workspace")));
            QTest::keyClick(menu, Qt::Key_Return);
            QTRY_VERIFY(popup(view) && popup(view) != menu);
            menu = popup(view);
            QVERIFY(QTest::qWaitForWindowExposed(menu));
            QTRY_VERIFY(namedItem(menu->contentItem(), QStringLiteral("Bottom")));
        }
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!anyPopup());
        QCOMPARE(manager.saveLayout(), before);
    }

    // Closing the window, or deleting the workspace and its manager, while
    // either menu is open takes the menus with them.
    void toolbarMoveMenusEndWithTheirWindowOrManager_data()
    {
        QTest::addColumn<bool>("destination"); QTest::addColumn<bool>("destroy");
        QTest::newRow("close-strip") << false << false; QTest::newRow("close-destination") << true << false;
        QTest::newRow("destroy-strip") << false << true; QTest::newRow("destroy-destination") << true << true;
    }
    void toolbarMoveMenusEndWithTheirWindowOrManager()
    {
        QFETCH(bool, destination); QFETCH(bool, destroy);
        Fixture f;
        auto& manager = *f.manager;
        const auto window = f.first.window;
        QVERIFY(f.focus(f.first));
        const QPointer<QQuickWindow> view = f.view(window);
        QVERIFY(manager.execute("window.toolbar.move", destination ? QVariantMap{{"strip", "workspace"}} : QVariantMap{}, window));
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

    void registryEnabledCanRegisterCommandsWithoutInvalidatingItsHandler()
    {
        WindowManager manager(WindowManager::Presentation::External);
        const auto window = manager.createWindow();
        int enabled = 0, executed = 0; bool registered = true;
        QVERIFY(manager.commands().add({"test.reentrant-enabled", "Reentrant command", "test", {},
            [&](const CommandContext&) {
                ++enabled;
                for (int index = 0; index < 100; ++index)
                    registered = manager.commands().add({QString("test.contribution.%1").arg(index), QString::number(index), "test", {}, {},
                        [](const CommandContext&) { return true; }}) && registered;
                return true;
            }, [&](const CommandContext& context) { ++executed; return context.window == window; }}));
        const auto before = manager.commands().commands().size();
        QVERIFY(manager.commands().execute("test.reentrant-enabled", manager.context(window)));
        QVERIFY(registered); QCOMPARE(enabled, 1); QCOMPARE(executed, 1);
        QCOMPARE(manager.commands().commands().size(), before + 100);
    }

    // A command's enabled check or its handler may delete the manager; the
    // command then fails without running further.
    void commandsCanDestroyTheirManager()
    {
        {
            auto manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
            const auto window = manager->createWindow();
            const QPointer<WindowManager> observer(manager.get());
            int executed = 0;
            QVERIFY(manager->commands().add({"test.destroy-enabled-owner", "Destroy enabled owner", "test", {},
                [&](const CommandContext&) { manager.reset(); return true; },
                [&](const CommandContext&) { ++executed; return true; }}));
            auto* raw = manager.get();
            QVERIFY(!raw->execute("test.destroy-enabled-owner", {}, window));
            QVERIFY(!observer); QCOMPARE(executed, 0);
        }
        {
            auto manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
            const auto window = manager->createWindow();
            const QPointer<WindowManager> observer(manager.get());
            QVERIFY(manager->commands().add({"test.destroy-owner", "Destroy command owner", "test", {}, {},
                [&](const CommandContext&) { manager.reset(); return false; }}));
            auto* raw = manager.get();
            QVERIFY(!raw->execute("test.destroy-owner", {}, window)); QVERIFY(!observer);
        }
    }
};

QTEST_MAIN(ViewCommandsTest)
#include "view_commands_test.moc"
