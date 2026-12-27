// SPDX-License-Identifier: MIT
// The command menus on a Quick workbench: a parent menu kept under its
// cascades, menus on a clicked tab or pane, a floating window's own strips, a
// late root menu in the menu strip's customization, menus going with their
// window and its kind, and a chosen command dropped with its workspace. What
// the menus list is in menu-descriptions.
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/status_bar_item.hpp"
#include "quick_tabs.hpp"
#include "quick_toolbar_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;
using namespace quick_toolbar_test;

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
// keeps the parent menu as it was: the same rows, none of them changed, and
// the parent's row still highlighted.
void MenuStructureTest::cascadingMenusKeepTheParentMenu()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto first = manager.createWindow(); manager.addTab(first, TabOptions{"A", "label", {}});
    const auto second = manager.createWindow(); manager.addTab(second, TabOptions{"B", "label", {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, first); manager.addTab(floating, TabOptions{"C", "label", {}});
    auto* view = f.show(first); QVERIFY(view);
    openMenu(view, QStringLiteral("window"));
    for (const auto window : {first, second, floating})
        QTRY_VERIFY(dropRow(view, window.toString(QUuid::WithoutBraces)));
    const QPointer<QQuickItem> row = dropRow(view, QStringLiteral("window.cycle"));
    QVERIFY(row);
    const QPointer<QQuickItem> menu = row->parentItem();
    const auto before = menu->childItems();
    std::vector<std::unique_ptr<QSignalSpy>> changes;
    for (auto* item : before)
        if (auto* entry = item->property("entry").value<QObject*>()) changes.push_back(std::make_unique<QSignalSpy>(entry, SIGNAL(changed())));
    QVERIFY(changes.size() > 3);
    QVERIFY(comesToRest(row));
    for (int iteration = 0; iteration < 3; ++iteration) {
        QVERIFY(keysTo(view, QStringLiteral("window.cycle")));
        QTest::keyClick(view, Qt::Key_Right);
        QVERIFY(keysTo(view, QStringLiteral("window.cycle.family")));
        QTest::keyClick(view, Qt::Key_Right);
        QTRY_VERIFY(dropRow(view, QStringLiteral("window.focusNext.family")));
        QVERIFY(menu);
        QCOMPARE(menu->childItems(), before);
        QVERIFY(row && row->property("highlighted").toBool());
        QTest::keyClick(view, Qt::Key_Left);
        QTRY_VERIFY(!dropRow(view, QStringLiteral("window.focusNext.family")));
        QTest::keyClick(view, Qt::Key_Left);
        QTRY_VERIFY(!dropRow(view, QStringLiteral("window.cycle.family")));
    }
    for (const auto& spy : changes) QCOMPARE(spy->count(), 0);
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
    if (paneMenu) {
        QTRY_VERIFY(content->window() == view && content->width() > 0);
        const auto point = content->mapToScene(content->boundingRect().center()).toPoint();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
        QCoreApplication::sendEvent(view, &event);
    } else {
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(manager.model().groupForTab(clickedTab))) && test::tabReady(group, clickedTab));
        QTest::mouseClick(view, Qt::RightButton, {}, view->mapFromGlobal(test::tabPoint(group, clickedTab)));
    }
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

// A floating window has only its menu and its tabs, on one row with the window
// buttons, without a status bar. The toolbars of the program can be shown.
void MenuStructureTest::floatingChromeHasOnlyItsLocalStrips()
{
    QuickFixture f;
    auto& manager = *f.manager;
    QVERIFY(manager.registerToolbar({"test.bar", "Test", {"window.settings"}}));
    const auto owner = manager.createWindow(); manager.addTab(owner, {QStringLiteral("Owner")});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, {QStringLiteral("Floating")});
    auto* view = f.show(floating); QVERIFY(view);
    QTRY_VERIFY(stripItem(view, "floating-menu") && stripItem(view, "floating-menu")->shown());
    QVERIFY(!stripItem(view, "test.bar")->shown()); QVERIFY(!stripItem(view, "menu"));
    QVERIFY(stripItem(view, "title")->shown());
    // Its one bar of tabs takes the place of the title, beside the menu.
    manager.addTab(floating, {QStringLiteral("Second")});
    QTRY_VERIFY(stripItem(view, "tabs")->shown() && !stripItem(view, "title")->shown());
    QCOMPARE(stripItem(view, "tabs")->place().top(), stripItem(view, "floating-menu")->place().top());
    auto* status = view->contentItem()->findChild<quick::StatusBarItem*>();
    QVERIFY(!status || !status->isVisible());
    QVERIFY(manager.setToolbarVisible(floating, "test.bar", true));
    QTRY_VERIFY(stripItem(view, "test.bar")->shown());
}

// A menu registered late has its title and can be hidden like the others, and
// one that was hidden before stays so.
void MenuStructureTest::lateRootMenusJoinTheMenuStripCustomization()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow(); manager.addTab(window, {QStringLiteral("One")});
    auto* view = f.show(window); QVERIFY(view);
    QVERIFY(manager.setToolbarItemVisible(window, "menu", "view", false));
    QVERIFY(manager.commands().add({"extension.top", "Inspect", "宿主", {}, {}, [](const CommandContext&) { return true; }, {"审计"}, 10}));
    const auto root = QStringLiteral("extension.审计");
    QTRY_VERIFY(menuTitle(view, root));
    QTRY_VERIFY(!menuTitle(view, "view"));
    QCOMPARE(manager.toolbarState(window, "menu")->hiddenItems, QStringList{"view"});
    askForMenu(view, middleOf(menuTitle(view, root)));
    QVERIFY(keysTo(view, "StripCustomizeMenu"));
    QTest::keyClick(view, Qt::Key_Right);
    QTRY_VERIFY(dropRow(view, root) && dropRow(view, "view"));
    QVERIFY(dropRow(view, root)->property("checked").toBool());
    QVERIFY(!dropRow(view, "view")->property("checked").toBool());
}

// Closing a window from its own menu releases the window and its menus.
// Promoting and demoting a window again and again gives it the menu
// strip of its kind, piles nothing up and keeps the content; closing the
// window releases the strip.
void MenuStructureTest::menusGoWithTheirWindowAndItsKind()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto root = manager.createWindow(); manager.addTab(root, {QStringLiteral("Root")});
    const auto closed = manager.createWindow(); manager.addTab(closed, {QStringLiteral("Closed")});
    const QPointer<QQuickWindow> closedView = f.show(closed); QVERIFY(closedView);
    const QPointer<StripItem> closedMenu = stripItem(closedView, "menu"); QVERIFY(closedMenu);
    openMenu(closedView, QStringLiteral("file"));
    choose(closedView, QStringLiteral("window.close"));
    QTRY_VERIFY(!manager.model().window(closed));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!closedView); QVERIFY(!closedMenu); QVERIFY(manager.model().window(root));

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
        QTRY_VERIFY(strip("menu") && !strip("floating-menu"));
        QVERIFY(manager.demoteWindow(floating, root));
        QTRY_VERIFY(strip("floating-menu") && !strip("menu"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto* view = f.workspace->window(floating);
        objects.append({view->findChildren<quick::MenuEntry*>().size(),
                        view->contentItem()->findChildren<StripItem*>().size()});
        QCOMPARE(f.workspace->content(pane), content.data());
        QCOMPARE(manager.model().tab(tab)->activePane, pane);
        QCOMPARE(manager.model().window(floating)->kind, WindowKind::Floating);
    }
    QCOMPARE(objects.last(), objects.first());
    QVERIFY(manager.promoteWindow(floating));
    QPointer<StripItem> last;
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
    openMenu(view, QStringLiteral("tools"));
    QVERIFY(keysTo(view, QStringLiteral("宿主.检查")));
    // Delivered directly, so that no events are processed after the choice.
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent key(type, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(view, &key);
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
