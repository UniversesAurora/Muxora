// SPDX-License-Identifier: MIT
// Tabs dragged between a manager's Quick windows. A tab moves to another
// group, window or rail; a folder tears out with its tabs, and a floating
// window joins a strip by its title. A drag shows a collapsed strip's rows
// and scrolls another window's strip. What a drag does in and out of its
// own strip is in quick-drag-drops.
#include "docking/drop_target.hpp"
#include "platform/window_order.hpp"
#include "quick/dock_guide_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/picture_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/window_chrome_item.hpp"
#include "quick_pointer.hpp"
#include "quick_settle.hpp"
#include "quick_tabs.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>
#include <cmath>

using namespace window_system;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

} // namespace

class QuickWorkspaceDragTest final : public QObject {
    Q_OBJECT
private slots:
    void tabsDragWithinAndAcrossGroups()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Drag"), QSize(900, 560)});
        const auto a = manager.addTab(window, named(QStringLiteral("Alpha")));
        const auto b = manager.addTab(window, named(QStringLiteral("Beta")));
        const auto c = manager.addTab(window, named(QStringLiteral("Gamma")));
        const auto first = manager.model().groupForTab(a);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const auto tabs = [&](GroupId group) { return manager.model().group(group)->tabs; };
        test::QuickPointer pointer(quickWindow);

        // Within its bar the tab follows the pointer and moves on release.
        QTRY_VERIFY(test::tabReady(dock->group(first), a) && test::tabReady(dock->group(first), c));
        auto from = test::tabPoint(dock->group(first), a);
        auto to = test::tabPoint(dock->group(first), c);
        pointer.press(from);
        pointer.move(to);
        pointer.release(to);
        QTRY_COMPARE(tabs(first), (QVector<TabId>{b, c, a}));

        // Onto another group's bar: the tab tears out, joins as a guest, and drops there.
        QVERIFY(manager.moveTab(c, first, Placement::Right));
        const auto second = manager.model().groupForTab(c);
        QVERIFY(second != first);
        QTRY_VERIFY(test::tabReady(dock->group(first), a) && test::tabReady(dock->group(second), c));
        from = test::tabPoint(dock->group(first), a);
        to = test::tabPoint(dock->group(second), c) + QPoint(30, 0);
        pointer.press(from);
        pointer.move(from + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(a) != first);
        pointer.move(to);
        QTRY_VERIFY(dock->group(second)->tabs()->guest().has_value());
        pointer.release(to);
        QTRY_COMPARE(tabs(second), (QVector<TabId>{c, a}));
        QCOMPARE(tabs(first), QVector<TabId>{b});
        QCOMPARE(manager.model().window(window)->activeGroup, second);

        // Escape ends the drag where it is; nothing moves.
        QTRY_VERIFY(test::tabReady(dock->group(second), a) && test::tabReady(dock->group(first), b));
        from = test::tabPoint(dock->group(second), a);
        to = test::tabPoint(dock->group(first), b) + QPoint(30, 0);
        pointer.press(from);
        pointer.move(from + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(a) != second);
        pointer.move(to);
        QTRY_VERIFY(dock->group(first)->tabs()->guest().has_value());
        pointer.escape();
        QTRY_COMPARE(tabs(second), (QVector<TabId>{c, a}));
        QCOMPARE(tabs(first), QVector<TabId>{b});

        // Torn out of its bar, the tab's window follows the pointer. Its
        // group was the only other one, so the remaining group fills the
        // window; over its content the guides show, and the lower one docks
        // the tab in a new group below it.
        const int leftEdge = dock->groupRect(first).left();
        QTRY_VERIFY(test::tabReady(dock->group(first), b));
        from = test::tabPoint(dock->group(first), b);
        const auto lifted = from + QPoint(0, 120);
        pointer.press(from);
        pointer.move(lifted);
        QTRY_VERIFY(!manager.model().group(first));
        QTRY_COMPARE(dock->groupRect(second).left(), leftEdge);
        DropQuery query;
        query.global = dock->groupContentRect(second).center();
        const auto guides = dropTargetAt(*dock, manager.model(), query).guides;
        const auto below = std::find_if(guides.cbegin(), guides.cend(),
            [](const DockGuide& guide) { return !guide.toEdge && guide.placement == Placement::Bottom; });
        QVERIFY(below != guides.cend());
        to = below->rect.center();
        pointer.move(to);
        auto* overlay = dock->findChild<quick::DockGuideItem*>();
        QVERIFY(overlay);
        QVERIFY(!overlay->squares().isEmpty() && overlay->selected() >= 0);
        pointer.release(to);
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(b))->windowId, window);
        const auto third = manager.model().groupForTab(b);
        QVERIFY(third != second);
        QTRY_VERIFY(dock->group(third));
        QTRY_VERIFY(dock->groupRect(third).top() > dock->groupRect(second).top());
        QCOMPARE(dock->groupRect(third).left(), dock->groupRect(second).left());
        QVERIFY(overlay->squares().isEmpty() && overlay->preview().isEmpty());
    }

    void tabsDragIntoAnotherWindow()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(520, 380)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        const auto staying = manager.addTab(source, named(QStringLiteral("Staying")));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(520, 380)});
        const auto other = manager.addTab(target, named(QStringLiteral("Other")));
        QTRY_VERIFY(workspace.window(source) && workspace.window(target));
        auto* from = workspace.window(source);
        auto* to = workspace.window(target);
        // Side by side, so the pointer is over exactly one of them.
        to->setPosition(from->frameGeometry().topRight() + QPoint(40, 0));
        QVERIFY(QTest::qWaitForWindowExposed(from) && QTest::qWaitForWindowExposed(to));
        auto* sourceDock = from->contentItem()->findChild<quick::DockSurfaceItem*>();
        auto* targetDock = to->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto sourceGroup = manager.model().groupForTab(moving);
        const auto targetGroup = manager.model().groupForTab(other);
        QTRY_VERIFY(sourceDock && targetDock && test::tabReady(sourceDock->group(sourceGroup), moving)
                    && test::tabReady(targetDock->group(targetGroup), other));
        QTRY_COMPARE(to->position(), from->frameGeometry().topRight() + QPoint(40, 0));
        // Another window covers the target's right half.
        auto behavior = manager.behavior(); behavior.revealDelayMs = 50; manager.setBehavior(behavior);
        QWindow cover;
        cover.setFlags(Qt::FramelessWindowHint);
        cover.setGeometry(QRect(to->geometry().center(), to->size() / 2));
        cover.show();
        QVERIFY(QTest::qWaitForWindowExposed(&cover));
        const auto covered = to->geometry().center() + QPoint(20, 20);
        const auto front = [&] { return stackedWindowAt(covered, [&](const QWindow* window) { return window == to || window == &cover; }); };
        QTRY_COMPARE(front(), &cover);

        // Resting on the target brings it to the front and welcomes the guest tab.
        test::QuickPointer pointer(from);
        const auto start = test::tabPoint(sourceDock->group(sourceGroup), moving);
        const auto end = test::tabPoint(targetDock->group(targetGroup), other) + QPoint(30, 0);
        pointer.press(start);
        pointer.move(start + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(moving) != sourceGroup);
        pointer.move(end);
        QTRY_VERIFY(targetDock->group(targetGroup)->tabs()->guest().has_value());
        QTRY_COMPARE(front(), to);
        pointer.release(end);
        QTRY_COMPARE(manager.model().group(targetGroup)->tabs, (QVector<TabId>{other, moving}));
        QCOMPARE(manager.model().group(sourceGroup)->tabs, QVector<TabId>{staying});
        QTRY_COMPARE(targetDock->group(targetGroup)->tabs()->rowCount(), 2);
    }

    // Tab during a drag: a list of the other windows opens, and the chosen
    // one comes back from the taskbar to receive the drop. Esc then returns
    // the tab.
    void tabDuringADragChoosesTheTargetWindow()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(520, 380)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(520, 380)});
        manager.addTab(target, named(QStringLiteral("Target tab")));
        QTRY_VERIFY(workspace.window(source) && workspace.window(target));
        auto* from = workspace.window(source);
        QPointer<QQuickWindow> to(workspace.window(target));
        QVERIFY(QTest::qWaitForWindowExposed(from));
        to->showMinimized();
        QTRY_VERIFY(to->windowStates() & Qt::WindowMinimized);
        from->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(from));
        auto* dock = from->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto sourceGroup = manager.model().groupForTab(moving);
        QTRY_VERIFY(dock && test::tabReady(dock->group(sourceGroup), moving));
        test::QuickPointer pointer(from);
        const auto start = test::tabPoint(dock->group(sourceGroup), moving);
        pointer.press(start);
        pointer.move(start + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(moving) != sourceGroup);
        QTest::keyClick(from, Qt::Key_Tab);
        QQuickWindow* list = nullptr;
        QTRY_VERIFY((list = [&]() -> QQuickWindow* {
            for (auto* window : QGuiApplication::topLevelWindows())
                if (window->type() == Qt::Popup && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
            return nullptr;
        }()));
        QVERIFY(QTest::qWaitForWindowExposed(list));
        QQuickItem* row = nullptr;
        const auto targetRow = target.toString(QUuid::WithoutBraces);
        QTRY_VERIFY((row = [&]() -> QQuickItem* {
            QList<QQuickItem*> items{list->contentItem()};
            while (!items.isEmpty()) {
                auto* item = items.takeFirst();
                if (item->objectName() == targetRow) return item;
                items += item->childItems();
            }
            return nullptr;
        }()));
        QTest::mouseClick(list, Qt::LeftButton, Qt::NoModifier, row->mapToScene(row->boundingRect().center()).toPoint());
        QTRY_VERIFY(to && !(to->windowStates() & Qt::WindowMinimized));
        pointer.escape();
        QTRY_COMPARE(manager.model().groupForTab(moving), sourceGroup);
    }

    // A tab dropped among the sticky tabs becomes sticky, and one dropped
    // among the others does not, whether sticky tabs share the row or sit on
    // a row of their own.
    void stickyDropsFollowTheSegmentTheyLandIn_data()
    {
        QTest::addColumn<bool>("separateRow");
        QTest::newRow("sameRow") << false;
        QTest::newRow("separateRow") << true;
    }
    void stickyDropsFollowTheSegmentTheyLandIn()
    {
        QFETCH(bool, separateRow);
        WindowManager manager;
        auto appearance = manager.tabAppearance();
        appearance.showIcons = false; appearance.showNewTabButton = false;
        appearance.stickyTabsOnSeparateRow = separateRow;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Sticky drops"), QSize(900, 360)});
        QVector<TabId> ids;
        for (int index = 0; index < 5; ++index) ids << manager.addTab(window, named(QStringLiteral("Tab %1").arg(index)));
        QVERIFY(manager.setTabSticky(ids[0], true)); QVERIFY(manager.setTabSticky(ids[1], true)); // [0 1 | 2 3 4]
        const auto group = manager.model().groupForTab(ids[0]);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        test::QuickPointer pointer(quickWindow);
        const auto dragOnto = [&](TabId dragged, TabId over, int expectedIndex, bool sticky) {
            auto* view = dock->group(group);
            QTRY_VERIFY(test::tabReady(view, dragged) && test::tabReady(view, over));
            const auto start = test::tabPoint(view, dragged);
            const auto destination = test::tabPoint(view, over);
            pointer.press(start);
            pointer.move(destination);
            pointer.release(destination);
            QTRY_COMPARE(manager.model().group(group)->tabs.indexOf(dragged), expectedIndex);
            QCOMPARE(manager.isTabSticky(dragged), sticky);
        };
        dragOnto(ids[4], ids[0], 0, true);  // [4 0 1 | 2 3]
        QCOMPARE(manager.model().group(group)->stickyTabs, 3);
        dragOnto(ids[0], ids[3], 4, false); // [4 1 | 2 3 0]
        QCOMPARE(manager.model().group(group)->stickyTabs, 2);
        QVERIFY(manager.model().validate());
    }

    void aDragOverACollapsedStripShowsEveryRow()
    {
        // Every row takes drops while a drag is over a collapsed strip, over
        // the pages rather than pushing them; the rows fold again once the
        // pointer leaves or the drag ends.
        WindowManager manager;
        auto appearance = manager.tabAppearance();
        appearance.multiline = true; appearance.showAllRows = false; appearance.rowExpansion = TabRowExpansion::Push;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Collapsed"), QSize(500, 400)});
        QVector<TabId> tabs;
        for (int index = 0; index < 30; ++index) tabs << manager.addTab(window, named(QStringLiteral("Tab %1").arg(index)));
        QVERIFY(manager.activateTab(tabs[0]));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto group = manager.model().groupForTab(tabs[0]);
        QTRY_VERIFY(dock && test::tabReady(dock->group(group), tabs[0]));
        auto* view = dock->group(group);
        const int singleRow = view->barRectGlobal().height();
        QVERIFY(singleRow > 0);
        const auto content = view->pageRectGlobal();

        test::QuickPointer pointer(quickWindow);
        const auto start = test::tabPoint(view, tabs[0]);
        const auto over = start + QPoint(20, 0);
        pointer.press(start);
        pointer.move(over);
        QTRY_VERIFY(view->barRectGlobal().height() > singleRow * 2);
        QCOMPARE(view->pageRectGlobal(), content);

        const auto away = quickWindow->frameGeometry().topRight() + QPoint(300, 120);
        pointer.move(away);
        QTRY_VERIFY(manager.model().group(manager.model().groupForTab(tabs[0]))->windowId != window);
        QTRY_COMPARE(view->barRectGlobal().height(), singleRow);

        pointer.move(over);
        QTRY_VERIFY(view->tabs()->guest().has_value());
        QTRY_VERIFY(view->barRectGlobal().height() > singleRow * 2);
        QCOMPARE(view->pageRectGlobal(), content);
        pointer.escape();
        QTRY_COMPARE(manager.model().groupForTab(tabs[0]), group);
        QTRY_COMPARE(view->barRectGlobal().height(), singleRow);
        QCOMPARE(view->pageRectGlobal(), content);
    }

    // Another window's strip scrolls under a carried tab, though the source
    // window holds the mouse: by the wheel, and while the pointer rests near
    // its end, until it leaves.
    void aDragScrollsAnotherWindowsStrip()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Scrolling"), QSize(560, 400)});
        QVector<TabId> tabs;
        for (int index = 0; index < 25; ++index) tabs << manager.addTab(window, named(QStringLiteral("Long tab title %1").arg(index)));
        QVERIFY(manager.activateTab(tabs[0]));
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(520, 380)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QTRY_VERIFY(workspace.window(window) && workspace.window(source));
        auto* target = workspace.window(window);
        auto* from = workspace.window(source);
        target->setPosition(from->frameGeometry().topRight() + QPoint(40, 0));
        QVERIFY(QTest::qWaitForWindowExposed(from) && QTest::qWaitForWindowExposed(target));
        QTRY_COMPARE(target->position(), from->frameGeometry().topRight() + QPoint(40, 0));
        auto* dock = target->contentItem()->findChild<quick::DockSurfaceItem*>();
        auto* sourceDock = from->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto group = manager.model().groupForTab(tabs[0]);
        const auto sourceGroup = manager.model().groupForTab(moving);
        QTRY_VERIFY(dock && sourceDock && test::tabReady(dock->group(group), tabs[0])
                    && test::tabReady(sourceDock->group(sourceGroup), moving));
        auto* flow = test::tabFlow(dock->group(group));
        QVERIFY(flow);
        QTRY_VERIFY(flow->property("range").toDouble() > 200);
        const auto viewRect = flow->property("view").toRectF();
        const QRect area(flow->mapToGlobal(viewRect.topLeft()).toPoint(), viewRect.size().toSize());

        test::QuickPointer pointer(from);
        const auto start = test::tabPoint(sourceDock->group(sourceGroup), moving);
        pointer.press(start);
        pointer.move(start + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(moving) != sourceGroup);
        pointer.move(area.center());
        QTRY_VERIFY(dock->group(group)->tabs()->guest().has_value());
        const double before = flow->property("scroll").toDouble();
        pointer.wheel({}, {0, -120});
        QTRY_VERIFY(flow->property("scroll").toDouble() > before);
        const double wheeled = flow->property("scroll").toDouble();
        pointer.move({area.right() - 6, area.center().y()});
        QTRY_VERIFY(flow->property("scroll").toDouble() > wheeled + 20);
        pointer.jump(target->frameGeometry().topRight() + QPoint(200, 100));
        QTRY_VERIFY(!dock->group(group)->tabs()->guest().has_value());
        const double stopped = flow->property("scroll").toDouble();
        QTest::qWait(150);
        QCOMPARE(flow->property("scroll").toDouble(), stopped);
        pointer.escape();
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(moving))->windowId, source);
        QVERIFY(manager.model().validate());
    }

    // A lifted tab moves among the rows of its strip without leaving it;
    // only past every row does it tear off, and Escape puts it back with
    // its page.
    void aMultilineDragTearsOffOnlyPastEveryRow()
    {
        WindowManager manager;
        auto appearance = manager.tabAppearance();
        appearance.multiline = true; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Multiline drag"), QSize(480, 420)});
        QVector<TabId> tabs;
        for (int index = 0; index < 9; ++index) tabs << manager.addTab(window, named(QStringLiteral("MMMM tab %1").arg(index + 1)));
        const auto source = tabs[1];
        const auto group = manager.model().groupForTab(source);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && test::tabReady(dock->group(group), tabs[0]) && test::tabReady(dock->group(group), tabs[6]));
        auto* view = dock->group(group);
        QTRY_VERIFY(test::tabPoint(view, tabs[6]).y() > test::tabPoint(view, tabs[0]).y() + 20);
        const auto pane = manager.model().tab(source)->activePane;
        QPointer<QQuickItem> page = workspace.content(pane);
        QVERIFY(page);

        test::QuickPointer pointer(quickWindow);
        const auto start = test::tabPoint(view, source);
        pointer.press(start);
        pointer.move(start + QPoint(15, 0));
        QCoreApplication::processEvents();
        QCOMPARE(manager.model().windows().size(), 1);
        // Onto a later row: still this bar, not torn off.
        const auto destination = test::tabPoint(view, tabs[6]);
        pointer.move(destination);
        QCoreApplication::processEvents();
        QCOMPARE(manager.model().windows().size(), 1);
        // Past every row it tears off, with its page.
        const auto bounds = view->barRectGlobal();
        const QPoint outside(bounds.center().x(), bounds.bottom() + 60);
        pointer.move(outside);
        QTRY_COMPARE(manager.model().windows().size(), 2);
        QCOMPARE(manager.model().tab(source)->activePane, pane);
        QCOMPARE(workspace.content(pane), page.data());
        pointer.escape();
        QTRY_COMPARE(manager.model().windows().size(), 1);
        QCOMPARE(manager.model().group(group)->tabs, tabs);
        QCOMPARE(workspace.content(pane), page.data());
    }

    void aRailTakesATabFromAStrip()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Rails"), QSize(560, 400)});
        const auto moving = manager.addTab(window, named(QStringLiteral("Moving")));
        manager.addTab(window, named(QStringLiteral("Staying")));
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTabToEdge(first, Edge::Left));
        QVERIFY(manager.moveTabToEdge(second, Edge::Left));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto central = manager.model().groupForTab(moving);
        QTRY_VERIFY(dock && dock->rail(Edge::Left) && dock->rail(Edge::Left)->buttons().size() == 2
                    && test::tabReady(dock->group(central), moving));
        const auto rail = [&] { return manager.model().autoHiddenTabs(window, Edge::Left); };
        // A rail button's point a quarter along it, in global coordinates.
        const auto along = [&](TabId tab, qreal fraction) {
            for (auto* button : dock->rail(Edge::Left)->buttons()) if (button->tab() == tab)
                return button->mapToGlobal(QPointF(button->width() / 2, button->height() * fraction)).toPoint();
            return QPoint();
        };

        // A strip's tab dropped at the second button's leading quarter goes
        // between the two; the rail opens a gap while the tab is over it.
        // The torn-out window hides there and the tab shows under the
        // pointer as the checked rail button it will become.
        test::QuickPointer pointer(quickWindow);
        const auto from = test::tabPoint(dock->group(central), moving);
        const auto to = along(second, 0.25);
        pointer.press(from);
        pointer.move(from + QPoint(0, 80));
        QTRY_VERIFY(manager.model().groupForTab(moving) != central);
        pointer.move(to);
        QTRY_VERIFY(!dock->railInsertionRectGlobal(Edge::Left).isEmpty());
        const auto carrier = workspace.window(manager.model().group(manager.model().groupForTab(moving))->windowId);
        QVERIFY(carrier && carrier != quickWindow);
        QCOMPARE(carrier->opacity(), 0.0);
        const auto carried = [&] {
            const auto buttons = dock->findChildren<quick::RailButtonItem*>();
            const auto found = std::find_if(buttons.cbegin(), buttons.cend(), [&](const quick::RailButtonItem* button) {
                return button->tab() == moving && button->isVisible()
                    && QRectF(button->mapToGlobal(QPointF()), button->size()).contains(QPointF(to));
            });
            return found == buttons.cend() ? nullptr : *found;
        };
        QVERIFY(carried() && carried()->isChecked());
        pointer.release(to);
        QTRY_COMPARE(rail(), (QVector<TabId>{first, moving, second}));
        QVERIFY(dock->railInsertionRectGlobal(Edge::Left).isEmpty());
        QVERIFY(!carried() || dock->rail(Edge::Left)->isAncestorOf(carried()));
    }

    void aFolderTearsOutWithItsTabs()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(520, 380)});
        const auto kept = manager.addTab(source, named(QStringLiteral("Kept")));
        const auto first = manager.addTab(source, named(QStringLiteral("First")));
        const auto second = manager.addTab(source, named(QStringLiteral("Second")));
        const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Pair"));
        QVERIFY(!folder.isNull());
        const auto railed = manager.addTab(source, named(QStringLiteral("Railed")));
        QVERIFY(manager.moveTabToEdge(railed, Edge::Left));
        QTRY_VERIFY(workspace.window(source));
        auto* from = workspace.window(source);
        QVERIFY(QTest::qWaitForWindowExposed(from));
        auto* dock = from->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto group = manager.model().groupForTab(kept);
        QTRY_VERIFY(dock && test::tabReady(dock->group(group), folder));
        const auto windowOf = [&](TabId tab) { return manager.model().group(manager.model().groupForTab(tab))->windowId; };
        test::QuickPointer pointer(from);
        const auto tearOut = [&](GroupId holder) {
            const auto start = test::tabPoint(dock->group(holder), folder);
            const auto end = from->frameGeometry().topRight() + QPoint(300, 120);
            pointer.press(start);
            pointer.move(end);
            return end;
        };

        // Out of the strip the folder moves whole into a new window; Escape
        // puts it back where it was.
        tearOut(group);
        QTRY_VERIFY(windowOf(first) != source);
        const auto created = windowOf(first);
        QCOMPARE(windowOf(second), created);
        QCOMPARE(manager.model().tab(first)->folder, folder);
        QCOMPARE(manager.model().group(group)->tabs, QVector<TabId>{kept});
        pointer.escape();
        QTRY_COMPARE(manager.model().group(group)->tabs, (QVector<TabId>{kept, first, second}));
        QCOMPARE(manager.model().tab(second)->folder, folder);
        QTRY_VERIFY(!workspace.window(created));

        // On a guide it docks whole as its own group, still a folder.
        QTRY_VERIFY(test::tabReady(dock->group(group), folder));
        tearOut(group);
        QTRY_VERIFY(windowOf(first) != source);
        const auto carrier = windowOf(first);
        DropQuery query;
        query.global = dock->groupContentRect(group).center();
        const auto guides = dropTargetAt(*dock, manager.model(), query).guides;
        const auto below = std::find_if(guides.cbegin(), guides.cend(),
            [](const DockGuide& guide) { return !guide.toEdge && guide.placement == Placement::Bottom; });
        QVERIFY(below != guides.cend());
        const auto guide = below->rect.center();
        pointer.move(guide);
        pointer.release(guide);
        QTRY_COMPARE(windowOf(first), source);
        const auto docked = manager.model().groupForTab(first);
        QVERIFY(docked != group);
        QCOMPARE(manager.model().group(docked)->tabs, (QVector<TabId>{first, second}));
        QCOMPARE(manager.model().tab(second)->folder, folder);
        QCOMPARE(manager.model().group(group)->tabs, QVector<TabId>{kept});
        QTRY_VERIFY(dock->group(docked) && dock->groupRect(docked).top() > dock->groupRect(group).top());
        QTRY_VERIFY(!workspace.window(carrier));

        // Released outside, it stays in its window, still a folder.
        QTRY_VERIFY(test::tabReady(dock->group(docked), folder));
        const auto end = tearOut(docked);
        QTRY_VERIFY(windowOf(first) != source);
        pointer.release(end);
        QTest::qWait(50);
        const auto torn = windowOf(first);
        QVERIFY(torn != source);
        QCOMPARE(manager.model().tab(second)->folder, folder);
        QCOMPARE(manager.model().group(group)->tabs, QVector<TabId>{kept});

        // Onto a rail its tabs go one by one; a rail holds no folders.
        QTRY_VERIFY(workspace.window(torn));
        auto* tornWindow = workspace.window(torn);
        QVERIFY(QTest::qWaitForWindowExposed(tornWindow));
        auto* tornDock = tornWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto holder = manager.model().groupForTab(first);
        QTRY_VERIFY(tornDock && test::tabReady(tornDock->group(holder), folder));
        QTRY_VERIFY(dock->rail(Edge::Left) && dock->rail(Edge::Left)->buttons().size() == 1);
        auto* button = dock->rail(Edge::Left)->buttons().first();
        const auto start = test::tabPoint(tornDock->group(holder), folder);
        const auto onRail = button->mapToGlobal(QPointF(button->width() / 2, button->height() * 0.75)).toPoint();
        // Tearing the folder out into a new window closes the emptied one;
        // later events go through a surviving window to the drag filter.
        const auto tornOut = start + QPoint(0, 150);
        test::QuickPointer tornPointer(tornWindow);
        tornPointer.press(start);
        tornPointer.jump(start + QPoint(12, 0));
        tornPointer.jump(tornOut);
        QTRY_VERIFY(windowOf(first) != torn);
        pointer.last = tornOut;
        pointer.move(onRail);
        pointer.release(onRail);
        QTRY_COMPARE(manager.model().autoHiddenTabs(source, Edge::Left), (QVector<TabId>{railed, first, second}));
        QVERIFY(!manager.model().folder(folder));
    }

    // The picture taken for a drag, shown over the page it was taken from,
    // changes nothing: the card shows through where the page is transparent.
    void aCarriedPictureLooksLikeThePage()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        QQmlEngine engine;
        workspace.setContentFactory([&engine](const TabOptions&, PaneId) {
            QQmlComponent component(&engine);
            component.setData("import QtQuick\nItem { Rectangle { x: 20; y: 20; width: 80; height: 60; color: '#c03020' }\n"
                              "Rectangle { x: 60; y: 50; width: 90; height: 70; color: '#6020a0ff' } }", {});
            return qobject_cast<QQuickItem*>(component.create());
        });
        const auto id = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Page"), QSize(520, 380)});
        const auto tab = manager.addTab(id, named(QStringLiteral("Page")));
        QTRY_VERIFY(workspace.window(id));
        auto* window = workspace.window(id);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dock = window->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && test::tabReady(dock->group(manager.model().groupForTab(tab)), tab));
        auto* group = dock->group(manager.model().groupForTab(tab));
        QTRY_VERIFY(window->isActive());
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane) && workspace.content(pane)->width() > 0);
        quick_settle::settle();
        const auto page = group->pagePicture().convertToFormat(QImage::Format_RGB32);
        QImage taken;
        group->takePagePicture([&](QImage picture) { taken = std::move(picture); });
        QTRY_VERIFY(!taken.isNull());
        QCOMPARE(taken.size(), page.size());
        QCOMPARE(taken.devicePixelRatio(), page.devicePixelRatio());
        workspace.content(pane)->setOpacity(0);
        quick_settle::settle();
        QVERIFY(group->pagePicture().convertToFormat(QImage::Format_RGB32) != page);
        group->setPagePreview(taken);
        quick_settle::settle();
        const auto shown = group->pagePicture().convertToFormat(QImage::Format_RGB32);
        int difference = 0;
        for (int y = 0; y < page.height(); ++y) for (int x = 0; x < page.width(); ++x) {
            const auto a = page.pixel(x, y), b = shown.pixel(x, y);
            difference = std::max({difference, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b))});
        }
        // Translucent parts blend once more through the picture, which rounds.
        QVERIFY2(difference <= 2, qPrintable(QString::number(difference)));
    }

    void aFloatingWindowDraggedByItsTitleJoinsAStrip()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(520, 380)});
        const auto other = manager.addTab(target, named(QStringLiteral("Other")));
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating"), QSize(360, 260)});
        const auto first = manager.addTab(floating, named(QStringLiteral("First")));
        const auto second = manager.addTab(floating, named(QStringLiteral("Second")));
        QTRY_VERIFY(workspace.window(target) && workspace.window(floating));
        auto* to = workspace.window(target);
        auto* carried = workspace.window(floating);
        const auto beside = to->frameGeometry().topRight() + QPoint(40, 0);
        carried->setPosition(beside);
        QVERIFY(QTest::qWaitForWindowExposed(to) && QTest::qWaitForWindowExposed(carried));
        QTRY_COMPARE(carried->position(), beside);
        auto* targetDock = to->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto group = manager.model().groupForTab(other);
        QTRY_VERIFY(targetDock && test::tabReady(targetDock->group(group), other));
        auto* carriedDock = carried->contentItem()->findChild<quick::DockSurfaceItem*>();
        const auto carriedGroup = manager.model().groupForTab(second);
        QTRY_VERIFY(carriedDock && test::tabReady(carriedDock->group(carriedGroup), second));
        auto* chrome = carried->contentItem()->findChild<quick::WindowChromeItem*>();
        QVERIFY(chrome && chrome->width() > 50);
        const auto carriedContent = carriedDock->group(carriedGroup)->pageRectGlobal().size();
        const auto preview = [&] {
            const auto* picture = targetDock->group(group)->findChild<quick::PictureItem*>();
            return picture && picture->isVisible() ? picture->picture() : QImage{};
        };

        // The drag room beside the title bar's tabs carries the whole window.
        const auto drop = test::tabPoint(targetDock->group(group), other) + QPoint(30, 0);
        test::QuickPointer targetPointer(to);
        const auto carry = [&] {
            const auto title = chrome->mapToGlobal(QPointF(chrome->width() - 16, chrome->height() / 2)).toPoint();
            test::QuickPointer carriedPointer(carried);
            carriedPointer.press(title);
            carriedPointer.move(title + QPoint(-30, 0));
            targetPointer.last = title + QPoint(-30, 0);
            targetPointer.move(drop);
        };

        // Escape puts the window back where it was.
        carry();
        QVERIFY(carried->position() != beside);
        QTRY_VERIFY(targetDock->group(group)->tabs()->guest().has_value());
        QCOMPARE(carried->opacity(), 0.0);
        QCOMPARE(preview().deviceIndependentSize().toSize(), carriedContent);
        targetPointer.escape();
        QCOMPARE(carried->position(), beside);
        QCOMPARE(carried->opacity(), 1.0);
        QVERIFY(!targetDock->group(group)->tabs()->guest().has_value());
        QVERIFY(preview().isNull());
        QCOMPARE(manager.model().group(group)->tabs, QVector<TabId>{other});

        // Dropped on the strip, all its tabs join it and the window closes.
        carry();
        QTRY_VERIFY(targetDock->group(group)->tabs()->guest().has_value());
        targetPointer.release(drop);
        QTRY_COMPARE(manager.model().group(group)->tabs, (QVector<TabId>{other, first, second}));
        QTRY_VERIFY(preview().isNull());
        QVERIFY(!manager.model().window(floating));
        QTRY_VERIFY(!workspace.window(floating));
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickWorkspaceDragTest, "quick-workspace-drag", Gui)
#include "quick_workspace_drag_test.moc"
