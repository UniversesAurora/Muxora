// SPDX-License-Identifier: MIT
// The command menus on a Quick workbench: a parent menu kept under its
// cascades, menus on a clicked tab or pane, a floating window's own strips, a
// late root menu in the menu strip's customization, menus going with their
// window and its kind, and a chosen command dropped with its workspace. What
// the menus list is in menu-descriptions.
#include "quick/button_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/status_bar_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QContextMenuEvent>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {
// A Quick workbench whose content items stay with their panes.
struct QuickFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    QuickFixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    ~QuickFixture() { workspace.reset(); }
    QQuickWindow* show(WindowId window) const
    {
        QQuickWindow* view = nullptr;
        if (!QTest::qWaitFor([&] { return (view = workspace->window(window)); })) return nullptr;
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) ? view : nullptr;
    }
};

// Moves the keyboard to the open menu's row named `id`, from its first row.
bool highlight(QQuickWindow* menu, const QString& id)
{
    QQuickItem* row = nullptr;
    if (!QTest::qWaitForWindowExposed(menu)
        || !QTest::qWaitFor([&] { return (row = namedItem(menu->contentItem(), id)); })) return false;
    QTest::keyClick(menu, Qt::Key_Home);
    for (int step = 0; step < 40 && !row->property("highlighted").toBool(); ++step) QTest::keyClick(menu, Qt::Key_Down);
    return row->property("highlighted").toBool();
}

// Opens a root of the window's menu bar with the mouse.
QQuickWindow* openRoot(QQuickWindow* view, const QString& root)
{
    auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip"));
    auto* button = bar ? namedItem(bar, root) : nullptr;
    if (!button) return nullptr;
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    if (!QTest::qWaitFor([&] { return popup(view); })) return nullptr;
    auto* menu = popup(view);
    return QTest::qWaitForWindowExposed(menu) ? menu : nullptr;
}

quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}
} // namespace

class MenuStructureTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void cascadingMenusKeepTheParentMenu();
    void contextMenusMoveTheClickedTabOrPane_data();
    void contextMenusMoveTheClickedTabOrPane();
    void floatingChromeHasOnlyItsLocalStrips();
    void lateRootMenusJoinTheMenuStripCustomization();
    void menusGoWithTheirWindowAndItsKind();
    void aChosenCommandIsDroppedWithItsWorkspace_data();
    void aChosenCommandIsDroppedWithItsWorkspace();
};

// Opening a submenu refreshes the commands' state. Done again and again, it
// keeps the parent menu as it was: the same rows, none of them changed,
// the parent's row still highlighted and the menu in its place.
void MenuStructureTest::cascadingMenusKeepTheParentMenu()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto first = manager.createWindow(); manager.addTab(first, TabOptions{"A", "label", {}});
    const auto second = manager.createWindow(); manager.addTab(second, TabOptions{"B", "label", {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, first); manager.addTab(floating, TabOptions{"C", "label", {}});
    auto* view = f.show(first); QVERIFY(view);
    auto* parent = openRoot(view, QStringLiteral("window")); QVERIFY(parent);
    const auto rows = [&] {
        QList<QQuickItem*> found, pending{parent->contentItem()};
        while (!pending.isEmpty()) {
            auto* item = pending.takeFirst();
            if (item->property("entry").value<QObject*>()) found.append(item);
            pending += item->childItems();
        }
        return found;
    };
    for (const auto window : {first, second, floating})
        QTRY_VERIFY(namedItem(parent->contentItem(), window.toString(QUuid::WithoutBraces)));
    const auto before = rows();
    std::vector<std::unique_ptr<QSignalSpy>> changes;
    for (auto* row : before) changes.push_back(std::make_unique<QSignalSpy>(row->property("entry").value<QObject*>(), SIGNAL(changed())));
    const auto geometry = parent->geometry();
    const auto opened = [](QQuickWindow* owner) {
        QQuickWindow* menu = nullptr;
        return QTest::qWaitFor([&] { return (menu = popup(owner)); }) && QTest::qWaitForWindowExposed(menu) ? menu : nullptr;
    };
    for (int iteration = 0; iteration < 3; ++iteration) {
        QVERIFY(highlight(parent, QStringLiteral("window.cycle")));
        QTest::keyClick(parent, Qt::Key_Right);
        auto* child = opened(parent); QVERIFY(child);
        QVERIFY(highlight(child, QStringLiteral("window.cycle.family")));
        QTest::keyClick(child, Qt::Key_Right);
        auto* grandchild = opened(child); QVERIFY(grandchild);
        QCOMPARE(rows(), before);
        QCOMPARE(parent->geometry(), geometry);
        QVERIFY(namedItem(parent->contentItem(), QStringLiteral("window.cycle"))->property("highlighted").toBool());
        QTest::keyClick(grandchild, Qt::Key_Left);
        QTRY_VERIFY(!popup(child));
        QTest::keyClick(child, Qt::Key_Left);
        QTRY_VERIFY(!popup(parent));
    }
    for (const auto& spy : changes) QCOMPARE(spy->count(), 0);
    QTest::keyClick(parent, Qt::Key_Escape);
    QTRY_VERIFY(!popup(view));
    QVERIFY(manager.model().validate().ok);
}

void MenuStructureTest::contextMenusMoveTheClickedTabOrPane_data()
{
    QTest::addColumn<bool>("paneMenu");
    QTest::newRow("tab-to-next-window") << false;
    QTest::newRow("pane-to-next-tab") << true;
}

// From the keyboard, the nested move menus of a tab that is not the
// current one, or of a pane that does not have the focus, move what was
// clicked: its content stays, and the rest stays where it was.
void MenuStructureTest::contextMenusMoveTheClickedTabOrPane()
{
    QFETCH(bool, paneMenu);
    QuickFixture f;
    auto& manager = *f.manager;
    const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(900, 600)});
    const auto clickedTab = manager.addTab(source, {QStringLiteral("Clicked")});
    const auto clickedPane = manager.model().tab(clickedTab)->activePane;
    PaneId retained;
    if (paneMenu) retained = manager.splitPane(clickedTab, clickedPane, Placement::Right);
    const auto otherTab = manager.addTab(source, {QStringLiteral("Other")});
    const auto target = paneMenu ? source : manager.createWindow();
    if (paneMenu) { QVERIFY(manager.activateTab(clickedTab)); QVERIFY(manager.focusPane(clickedTab, retained)); }
    else QVERIFY(manager.activateTab(otherTab));
    auto* view = f.show(source); QVERIFY(view);
    QPointer<QQuickItem> content;
    QTRY_VERIFY((content = f.workspace->content(clickedPane)));
    QPoint point;
    if (paneMenu) {
        QTRY_VERIFY(content->window() == view && content->width() > 0);
        point = content->mapToScene(content->boundingRect().center()).toPoint();
    } else {
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        QTRY_VERIFY(dock->group(manager.model().groupForTab(clickedTab)));
        auto* bar = dock->group(manager.model().groupForTab(clickedTab))->tabBar();
        QTRY_VERIFY(!bar->controller().tabRect(bar->controller().indexOf(clickedTab)).isEmpty());
        point = bar->mapToScene(bar->controller().tabRect(bar->controller().indexOf(clickedTab)).center()).toPoint();
    }
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
    QCoreApplication::sendEvent(view, &event);
    QTRY_VERIFY(popup(view));
    auto* menu = popup(view);
    for (const auto& branch : paneMenu ? QStringList{"pane.move", "pane.move.tab"} : QStringList{"tab.move", "tab.move.window"}) {
        QVERIFY2(highlight(menu, branch), qPrintable(branch));
        QTest::keyClick(menu, Qt::Key_Right);
        QTRY_VERIFY(popup(menu));
        menu = popup(menu);
    }
    QVERIFY(highlight(menu, paneMenu ? QStringLiteral("pane.moveToTab.next") : QStringLiteral("workspace.moveTabToWindow.next")));
    QTest::keyClick(menu, Qt::Key_Return);
    if (paneMenu) {
        QTRY_COMPARE(manager.model().tabForPane(clickedPane), otherTab);
        QCOMPARE(manager.model().panes(clickedTab), QVector<PaneId>{retained});
        QCOMPARE(manager.model().tab(otherTab)->activePane, clickedPane);
    } else {
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(clickedTab))->windowId, target);
        QCOMPARE(manager.model().group(manager.model().groupForTab(otherTab))->windowId, source);
    }
    QCOMPARE(f.workspace->content(clickedPane), content.data());
    QVERIFY(manager.model().validate().ok);
    QTRY_VERIFY(!popup(view));
}

// A floating window's chrome holds only its menu, title and window
// controls, on one row, without the workspace toolbar or a status bar.
void MenuStructureTest::floatingChromeHasOnlyItsLocalStrips()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto owner = manager.createWindow(); manager.addTab(owner, {QStringLiteral("Owner")});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, {QStringLiteral("Floating")});
    auto* view = f.show(floating); QVERIFY(view);
    QPointer<quick::CommandStripItem> menu, title, controls;
    QTRY_VERIFY((menu = stripItem(view, "floating-menu")) && (title = stripItem(view, "title"))
                && (controls = stripItem(view, "caption-controls")));
    QTRY_VERIFY(menu->isVisible() && title->isVisible() && controls->isVisible());
    QCOMPARE(qRound(menu->mapToScene(QPointF()).y()), qRound(title->mapToScene(QPointF()).y()));
    QCOMPARE(qRound(controls->mapToScene(QPointF()).y()), qRound(title->mapToScene(QPointF()).y()));
    QVERIFY(!stripItem(view, "workspace")); QVERIFY(!stripItem(view, "menu"));
    auto* status = view->contentItem()->findChild<quick::StatusBarItem*>();
    QVERIFY(!status || !status->isVisible());
}

// A root menu registered late shows in the menu bar and in the menu
// strip's customization, and a root hidden there before stays hidden.
void MenuStructureTest::lateRootMenusJoinTheMenuStripCustomization()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow(); manager.addTab(window, {QStringLiteral("One")});
    auto* view = f.show(window); QVERIFY(view);
    QVERIFY(manager.setToolbarItemVisible(window, "menu", "view", false));
    QVERIFY(manager.commands().add({"extension.top", "Inspect", "宿主", {}, {}, [](const CommandContext&) { return true; }, {"审计"}, 10}));
    auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
    const auto root = QStringLiteral("extension.审计");
    QTRY_VERIFY(namedItem(bar, root) && namedItem(bar, root)->isVisible());
    QTRY_VERIFY(!namedItem(bar, QStringLiteral("view")) || !namedItem(bar, QStringLiteral("view"))->isVisible());
    QCOMPARE(manager.toolbarState(window, "menu")->hiddenItems, QStringList{"view"});
    QVERIFY(manager.setToolbarsLocked(window, false));
    QPointer<quick::CommandStripItem> strip;
    QTRY_VERIFY((strip = stripItem(view, "menu")));
    auto* more = strip->findChild<quick::ButtonItem*>("StripOverflowButton"); QVERIFY(more);
    QTRY_VERIFY(more->isVisible() && qRound(more->x() + more->width()) == qRound(strip->width()));
    QTest::mouseClick(view, Qt::LeftButton, {}, more->mapToScene(more->boundingRect().center()).toPoint());
    QTRY_VERIFY(popup(view));
    auto* options = popup(view);
    QVERIFY(highlight(options, QStringLiteral("StripCustomizeMenu")));
    QTest::keyClick(options, Qt::Key_Right);
    QTRY_VERIFY(popup(options));
    auto* customize = popup(options); QVERIFY(QTest::qWaitForWindowExposed(customize));
    QQuickItem* audit = nullptr;
    QTRY_VERIFY((audit = namedItem(customize->contentItem(), root)));
    QVERIFY(audit->property("checked").toBool());
    auto* hidden = namedItem(customize->contentItem(), QStringLiteral("view")); QVERIFY(hidden);
    QVERIFY(!hidden->property("checked").toBool());
    QTest::keyClick(customize, Qt::Key_Escape);
    QTest::keyClick(options, Qt::Key_Escape);
    QTRY_VERIFY(!popup(view));
    QCOMPARE(manager.toolbarState(window, "menu")->hiddenItems, QStringList{"view"});
}

// Closing a window from its own menu releases the window and its menus.
// Promoting and demoting a window again and again renames its one menu
// strip for the kind, piles nothing up and keeps the content; closing the
// window releases the strip.
void MenuStructureTest::menusGoWithTheirWindowAndItsKind()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto root = manager.createWindow(); manager.addTab(root, {QStringLiteral("Root")});
    const auto closed = manager.createWindow(); manager.addTab(closed, {QStringLiteral("Closed")});
    const QPointer<QQuickWindow> closedView = f.show(closed); QVERIFY(closedView);
    const QPointer<QQuickItem> closedBar = namedItem(closedView->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(closedBar);
    auto* file = openRoot(closedView, QStringLiteral("file")); QVERIFY(file);
    auto* close = namedItem(file->contentItem(), QStringLiteral("window.close")); QVERIFY(close);
    QTest::mouseClick(file, Qt::LeftButton, Qt::NoModifier, close->mapToScene(close->boundingRect().center()).toPoint());
    QTRY_VERIFY(!manager.model().window(closed));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!closedView); QVERIFY(!closedBar); QVERIFY(manager.model().window(root));

    const auto tab = manager.addTab(root, {QStringLiteral("Movable")});
    const auto pane = manager.model().tab(tab)->activePane;
    QPointer<QQuickItem> content;
    QTRY_VERIFY((content = f.workspace->content(pane)));
    const auto floating = manager.detachTab(tab); QVERIFY(!floating.isNull());
    const auto strip = [&](const QString& id) {
        auto* view = f.workspace->window(floating);
        return view ? stripItem(view, id) : nullptr;
    };
    QVector<QPair<qsizetype, qsizetype>> objects;
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(manager.promoteWindow(floating));
        QPointer<quick::CommandStripItem> menuStrip;
        QTRY_VERIFY((menuStrip = strip("menu")));
        QVERIFY(manager.demoteWindow(floating, root));
        QTRY_VERIFY(strip("floating-menu"));
        // One menu strip serves both kinds, and nothing piles up.
        QCOMPARE(strip("floating-menu"), menuStrip.data());
        QVERIFY(!strip("menu"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto* view = f.workspace->window(floating);
        objects.append({view->findChildren<quick::MenuEntry*>().size(),
                        view->contentItem()->findChildren<quick::CommandStripItem*>().size()});
        QCOMPARE(f.workspace->content(pane), content.data());
        QCOMPARE(manager.model().tab(tab)->activePane, pane);
        QCOMPARE(manager.model().window(floating)->kind, WindowKind::Floating);
    }
    QCOMPARE(objects.last(), objects.first());
    QVERIFY(manager.promoteWindow(floating));
    QPointer<quick::CommandStripItem> last;
    QTRY_VERIFY((last = strip("menu")));
    QVERIFY(manager.requestCloseWindow(floating));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!last);
    QVERIFY(manager.model().window(root)); QVERIFY(manager.model().validate().ok);
}

void MenuStructureTest::aChosenCommandIsDroppedWithItsWorkspace_data()
{
    QTest::addColumn<bool>("dropped");
    QTest::newRow("kept") << false; QTest::newRow("dropped") << true;
}

// A menu runs its choice once the event that chose it has returned. If the
// host deletes the workspace and its manager in between, the choice goes
// with them; otherwise it runs once.
void MenuStructureTest::aChosenCommandIsDroppedWithItsWorkspace()
{
    QFETCH(bool, dropped);
    QuickFixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow(); manager.addTab(window, {QStringLiteral("One")});
    int executions = 0;
    QVERIFY(manager.commands().add({"宿主.检查", "检查宿主", "宿主", {}, {},
        [&](const CommandContext&) { ++executions; return true; }, {"tools"}, 10}));
    auto* view = f.show(window); QVERIFY(view);
    auto* menu = openRoot(view, QStringLiteral("tools")); QVERIFY(menu);
    QVERIFY(highlight(menu, QStringLiteral("宿主.检查")));
    // Delivered directly, so that no events are processed after the choice.
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent key(type, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(menu, &key);
    }
    QCOMPARE(executions, 0);
    if (!dropped) { QTRY_COMPARE(executions, 1); return; }
    const QPointer<WindowManager> owner = f.manager.get();
    f.workspace.reset(); f.manager.reset();
    QVERIFY(!owner);
    // A choice still queued would run now.
    QTest::qWait(50);
    QCOMPARE(executions, 0);
}

WINDOW_SYSTEM_TEST_MAIN(MenuStructureTest, "menu-structure", Gui)
#include "menu_structure_test.moc"
