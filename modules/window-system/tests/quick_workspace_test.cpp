// SPDX-License-Identifier: MIT
// Phase 10.3: the Quick workspace builds its windows from an External
// manager's notifications. Every model window gets a Quick window, the
// active tab's panes show their content, and pane content keeps its identity
// while its tab moves between windows.
#include "quick/button_item.hpp"
#include "quick/command_strip_host_item.hpp"
#include "quick/status_bar_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/split_tree_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/window_chrome_item.hpp"
#include "style/frame_motion.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QJsonArray>
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <QMenuBar>
#include <QWidget>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QtMath>

using namespace window_system;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

// Content shows when it sits in a window, visible, with a real size.
bool shownIn(const QQuickItem* item, const QQuickWindow* window)
{
    if (!item || item->window() != window || item->width() <= 0 || item->height() <= 0) return false;
    for (auto* ancestor = item; ancestor; ancestor = ancestor->parentItem())
        if (!ancestor->isVisible()) return false;
    return true;
}

quick::GroupItem* groupOf(const QQuickWindow* window, int index = 0)
{
    const auto groups = window->contentItem()->findChildren<quick::GroupItem*>();
    return index < groups.size() ? groups.at(index) : nullptr;
}

// Runs a callback from inside the layout that resizes it.
class ResizeCallbackItem final : public QQuickItem {
public:
    std::function<void()> resized;
protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override
    {
        QQuickItem::geometryChange(now, previous);
        if (now.size() == previous.size() || !resized) return;
        const auto callback = std::exchange(resized, nullptr);
        callback();
    }
};

// What a Quick window holds at the moment it is shown.
class ShowProbe final : public QObject {
public:
    struct Shown { int groups = 0; bool laidOut = false; };
    QVector<Shown> shown;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* window = qobject_cast<QQuickWindow*>(watched);
        if (event->type() != QEvent::Show || !window) return false;
        const auto groups = window->contentItem()->findChildren<quick::GroupItem*>();
        Shown state{int(groups.size()), !groups.isEmpty()};
        for (auto* group : groups)
            state.laidOut = state.laidOut && group->width() > 0 && group->height() > 0
                && group->tabBar()->width() > 0 && group->tabBar()->height() > 0;
        shown.append(state);
        return false;
    }
};

// The first visible descendant whose class name contains `type`, with its
// rectangle in the window.
QRect widgetIn(QWidget* window, const char* type, const QString& name = {})
{
    for (auto* child : window->findChildren<QWidget*>())
        if (child->isVisible() && QByteArray(child->metaObject()->className()).contains(type) && (name.isEmpty() || child->objectName() == name))
            return QRect(child->mapTo(window, QPoint()), child->size());
    return {};
}
QRect itemIn(QQuickWindow* window, const char* type, const QString& name = {})
{
    QList<QQuickItem*> items{window->contentItem()};
    while (!items.isEmpty()) {
        auto* item = items.takeFirst();
        if (item->isVisible() && QByteArray(item->metaObject()->className()).contains(type) && (name.isEmpty() || item->objectName() == name))
            return QRectF(item->mapToScene(QPointF()), item->size()).toRect();
        items += item->childItems();
    }
    return {};
}

// Moves the held mouse in steps, as a hand does.
void moveHeld(QWindow* window, QPoint from, QPoint to)
{
    for (int step = 1; step <= 8; ++step) QTest::mouseMove(window, from + (to - from) * step / 8);
}

} // namespace

class QuickWorkspaceTest final : public QObject {
    Q_OBJECT
private slots:
    // A new window shows its groups laid out, as a widget window shows its
    // laid-out children: its first frame is not a layout in progress whose
    // later steps (a selected tab joining its card) would then animate.
    void windowsShowWithTheirGroupsLaidOut()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        ShowProbe probe;
        qApp->installEventFilter(&probe);
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(900, 700)});
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTab(second, manager.model().groupForTab(first), Placement::Right));
        QTRY_VERIFY(workspace.window(window) && workspace.window(window)->isVisible());
        qApp->removeEventFilter(&probe);
        QVERIFY(!probe.shown.isEmpty());
        QCOMPARE(probe.shown.first().groups, 2);
        QVERIFY(probe.shown.first().laidOut);
    }

    // The rows sit where the Widgets window puts them: below a one-pixel
    // border along the top of a normal window, none when maximized; menu
    // titles as high as QMenuBar makes them; toolbar buttons as wide as
    // QToolButton, with the menu strip keeping its options tail.
    void rowsMatchTheWidgetsWindow()
    {
        InterfaceAppearanceController appearance;
        WindowManager widgets;
        const auto widgetsWindow = widgets.createWindow(WindowKind::Workbench, {QStringLiteral("Widgets"), QSize(900, 700)});
        widgets.addTab(widgetsWindow, new QWidget, named(QStringLiteral("First")));
        widgets.showWindow(widgetsWindow);
        auto* top = widgets.windowWidget(widgetsWindow);
        QVERIFY(QTest::qWaitForWindowExposed(top));
        QTRY_VERIFY(widgetIn(top, "DockSurface").height() > 0 && widgetIn(top, "TabBar").height() > 0);
        auto* menuBar = top->findChild<QMenuBar*>(QStringLiteral("MenuStrip"));
        QVERIFY(menuBar && !menuBar->actions().isEmpty());

        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Quick"), QSize(900, 700)});
        manager.addTab(window, named(QStringLiteral("First")));
        QTRY_VERIFY(workspace.window(window) && workspace.window(window)->isVisible());
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        QTRY_VERIFY(itemIn(view, "TabBarItem").height() > 0);
        QCOMPARE(itemIn(view, "ApplicationMenuBar", QStringLiteral("MenuStrip")).topLeft(), widgetIn(top, "QMenuBar", QStringLiteral("MenuStrip")).topLeft());
        QCOMPARE(itemIn(view, "DockSurfaceItem").top(), widgetIn(top, "DockSurface").top());
        QCOMPARE(itemIn(view, "TabBarItem"), widgetIn(top, "TabBar"));
        QCOMPARE(itemIn(view, "MenuBarItem", QStringLiteral("file")).size(), menuBar->actionGeometry(menuBar->actions().first()).size());

        // Toolbar buttons and the strips' option tails, the menu strip's too.
        for (const auto* name : {"StripCommandButton", "StripOverflowButton"}) {
            QVector<QRect> widgetRects, quickRects;
            for (auto* child : top->findChildren<QWidget*>(QString::fromLatin1(name)))
                if (child->isVisible()) widgetRects.append(QRect(child->mapTo(top, QPoint()), child->size()));
            QList<QQuickItem*> items{view->contentItem()};
            while (!items.isEmpty()) {
                auto* item = items.takeFirst();
                if (item->isVisible() && item->objectName() == QLatin1String(name))
                    quickRects.append(QRectF(item->mapToScene(QPointF()), item->size()).toRect());
                items += item->childItems();
            }
            const auto byPosition = [](const QRect& a, const QRect& b) { return std::pair(a.y(), a.x()) < std::pair(b.y(), b.x()); };
            std::sort(widgetRects.begin(), widgetRects.end(), byPosition);
            std::sort(quickRects.begin(), quickRects.end(), byPosition);
            QVERIFY(!widgetRects.isEmpty());
            QCOMPARE(quickRects, widgetRects);
        }

        const int toolbars = itemIn(view, "CommandStripHostItem", QStringLiteral("CommandToolbars")).height();
        QCOMPARE(itemIn(view, "DockSurfaceItem").top(), 1 + toolbars);
        view->showMaximized();
        QTRY_COMPARE(itemIn(view, "DockSurfaceItem").top(), toolbars);
    }

    void activeTabsShowTheirPanes()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions& options, PaneId) {
            auto* item = new QQuickItem; item->setObjectName(options.title); return item;
        });
        const auto window = manager.createWindow();
        const auto shell = manager.addTab(window, named(QStringLiteral("Shell")));
        const auto files = manager.addTab(window, named(QStringLiteral("Files")));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        const auto shellPane = manager.model().tab(shell)->activePane;
        const auto filesPane = manager.model().tab(files)->activePane;
        QPointer<QQuickItem> shellContent = workspace.content(shellPane);
        QPointer<QQuickItem> filesContent = workspace.content(filesPane);
        QVERIFY(shellContent && filesContent);
        QCOMPARE(filesContent->objectName(), QStringLiteral("Files"));
        QTRY_VERIFY(shownIn(filesContent, quickWindow));
        QVERIFY(!shownIn(shellContent, quickWindow));
        auto* group = groupOf(quickWindow);
        QVERIFY(group); QCOMPARE(group->count(), 2); QCOMPARE(group->currentIndex(), 1);
        // The pane fills the group's content area.
        const auto content = group->contentRect();
        QCOMPARE(filesContent->mapRectToItem(group, filesContent->boundingRect()).toRect(), content);

        manager.activateTab(shell);
        QTRY_VERIFY(shownIn(shellContent, quickWindow));
        QVERIFY(!shownIn(filesContent, quickWindow));
        QCOMPARE(group->currentIndex(), 0);

        // A split shows both panes side by side within the same area.
        const auto split = manager.splitPane(shell, shellPane, Placement::Right);
        QTRY_VERIFY(shownIn(workspace.content(split), quickWindow));
        QVERIFY(shownIn(shellContent, quickWindow));
        const auto left = shellContent->mapRectToItem(group, shellContent->boundingRect());
        const auto right = workspace.content(split)->mapRectToItem(group, workspace.content(split)->boundingRect());
        QVERIFY(left.right() <= right.left()); QVERIFY(left.width() > 0); QVERIFY(right.width() > 0);
        QCOMPARE(left.top(), right.top()); QCOMPARE(left.height(), right.height());

        // Closing a tab removes its label and releases its content.
        manager.closeTab(files);
        QTRY_VERIFY(!filesContent);
        QCOMPARE(group->count(), 1);
        QVERIFY(shownIn(shellContent, quickWindow));
    }

    void contentKeepsItsIdentityAcrossWindows()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow();
        const auto moving = manager.addTab(first, named(QStringLiteral("Moving")));
        manager.addTab(first, named(QStringLiteral("Staying")));
        const auto second = manager.createWindow();
        manager.addTab(second, named(QStringLiteral("Other")));
        QTRY_VERIFY(workspace.window(first) && workspace.window(second));
        const auto pane = manager.model().tab(moving)->activePane;
        QPointer<QQuickItem> content = workspace.content(pane);
        QVERIFY(content);

        QVERIFY(manager.moveTabToWindow(moving, second));
        manager.activateTab(moving);
        QTRY_VERIFY(shownIn(content, workspace.window(second)));
        QCOMPARE(workspace.content(pane), content.data());
        QCOMPARE(groupOf(workspace.window(first))->count(), 1);
        QCOMPARE(groupOf(workspace.window(second))->count(), 2);
    }

    void pinnedRegionsSitAroundTheCenterAndKeepTheirExtent()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto center = manager.addTab(window, named(QStringLiteral("Center")));
        const auto left = manager.addTab(window, named(QStringLiteral("Left")));
        const auto bottom = manager.addTab(window, named(QStringLiteral("Bottom")));
        QVERIFY(manager.moveTabToEdge(left, Edge::Left, true));
        QVERIFY(manager.moveTabToEdge(bottom, Edge::Bottom, true));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const auto& model = manager.model();
        const auto leftGroup = model.groupForTab(left), bottomGroup = model.groupForTab(bottom);
        const auto centerGroup = model.groupForTab(center);
        QTRY_VERIFY(!dock->groupRect(leftGroup).isEmpty());
        const auto leftRect = dock->groupRect(leftGroup);
        const auto centerRect = dock->groupRect(centerGroup);
        const auto bottomRect = dock->groupRect(bottomGroup);
        // The bottom region spans the window; the left one sits beside the center.
        QCOMPARE(leftRect.width(), model.group(leftGroup)->edgeExtent);
        QCOMPARE(bottomRect.height(), model.group(bottomGroup)->edgeExtent);
        QVERIFY(leftRect.right() < centerRect.left());
        QCOMPARE(leftRect.top(), centerRect.top());
        QVERIFY(bottomRect.top() > centerRect.bottom());
        QCOMPARE(bottomRect.left(), leftRect.left());
        QVERIFY(bottomRect.right() >= centerRect.right());

        // A wider window gives every extra pixel to the center.
        quickWindow->resize(quickWindow->width() + 120, quickWindow->height());
        QTRY_COMPARE(dock->groupRect(centerGroup).width(), centerRect.width() + 120);
        QCOMPARE(dock->groupRect(leftGroup).width(), leftRect.width());

        // Dragging the divider saves the region's new extent.
        const QPoint grab((leftRect.right() + dock->groupRect(centerGroup).left()) / 2, centerRect.center().y());
        QTest::mousePress(quickWindow, Qt::LeftButton, Qt::NoModifier, grab);
        QTest::mouseMove(quickWindow, grab + QPoint(60, 0));
        QTest::mouseRelease(quickWindow, Qt::LeftButton, Qt::NoModifier, grab + QPoint(60, 0));
        QTRY_COMPARE(model.group(leftGroup)->edgeExtent, leftRect.width() + 60);
        QTRY_COMPARE(dock->groupRect(leftGroup).width(), leftRect.width() + 60);
    }

    void sidebarTabsOpenInAPanelOverTheWindow()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto center = manager.addTab(window, named(QStringLiteral("Center")));
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTabToEdge(first, Edge::Bottom));
        QVERIFY(manager.moveTabToEdge(second, Edge::Bottom));
        manager.activateTab(center);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(dock->rail(Edge::Bottom));
        auto* rail = dock->rail(Edge::Bottom);
        QCOMPARE(rail->buttons().size(), 2);
        QVERIFY(!dock->rail(Edge::Left));
        // The rail spans the bottom; the groups end above it.
        QCOMPARE(int(rail->y() + rail->height()), int(dock->height()));
        QCOMPARE(int(rail->width()), int(dock->width()));
        QVERIFY(dock->groupRect(manager.model().groupForTab(center)).bottom() < rail->y());

        const auto click = [&](const QQuickItem* item) {
            QTest::mouseClick(quickWindow, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto* button = rail->buttons().at(1);
        QCOMPARE(button->tab(), second);
        click(button);
        QTRY_VERIFY(dock->peek());
        QCOMPARE(dock->peekTab(), second);
        QVERIFY(button->isChecked());
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(second))->activeTab, second);
        // The panel rests on the rail, across the window, with the tab's content.
        auto* peek = dock->peek();
        QCOMPARE(int(peek->y() + peek->height()), int(rail->y()));
        QCOMPARE(int(peek->width()), int(dock->width()));
        QPointer<QQuickItem> content = workspace.content(manager.model().tab(second)->activePane);
        QTRY_VERIFY(shownIn(content, quickWindow));
        QVERIFY(content->mapRectToItem(dock, content->boundingRect()).bottom() <= rail->y());

        QTest::keyClick(quickWindow, Qt::Key_Escape);
        QVERIFY(!dock->peek());
        QVERIFY(!button->isChecked());
        QVERIFY(!shownIn(content, quickWindow));

        // A click elsewhere closes the panel; clicking its button toggles it.
        click(button);
        QTRY_VERIFY(dock->peek());
        click(dock->group(manager.model().groupForTab(center)));
        QVERIFY(!dock->peek());
        click(button);
        QTRY_VERIFY(dock->peek());
        click(button);
        QVERIFY(!dock->peek());

        // The handle on its free side resizes the panel, and the tab keeps
        // that size.
        click(button);
        QTRY_VERIFY(dock->peek());
        peek = dock->peek();
        auto* handle = peek->findChild<QQuickItem*>(QStringLiteral("PeekResizeHandle"));
        QVERIFY(handle);
        const int height = int(peek->height());
        const auto grip = handle->mapToScene(handle->boundingRect().center()).toPoint();
        QTest::mousePress(quickWindow, Qt::LeftButton, {}, grip);
        moveHeld(quickWindow, grip, grip - QPoint(0, 40));
        QTest::mouseRelease(quickWindow, Qt::LeftButton, {}, grip - QPoint(0, 40));
        QTRY_COMPARE(int(dock->peek()->height()), height + 40);
        QCOMPARE(int(dock->peek()->y() + dock->peek()->height()), int(rail->y()));
        QCOMPARE(manager.peekSizePolicy(second, Edge::Bottom).height, std::optional<int>(height + 40));

        // Its title drags the tab out as the rail button does, its page in
        // the carrying window; Escape puts it back on the rail.
        const QPointer<QQuickItem> page = workspace.content(manager.model().tab(second)->activePane);
        QVERIFY(page);
        const auto title = peek->mapToScene(QPointF(peek->width() / 4, 6)).toPoint();
        QTest::mousePress(quickWindow, Qt::LeftButton, {}, title);
        moveHeld(quickWindow, title, title - QPoint(0, 120));
        QVERIFY(!dock->peek());
        const auto carrier = manager.model().group(manager.model().groupForTab(second))->windowId;
        QVERIFY(carrier != window);
        QCOMPARE(manager.model().windows().size(), 2);
        QCOMPARE(page->window(), workspace.window(carrier));
        QTest::keyClick(quickWindow, Qt::Key_Escape);
        QTest::mouseRelease(quickWindow, Qt::LeftButton, {}, title - QPoint(0, 120));
        QTRY_COMPARE(manager.model().autoHiddenTabs(window, Edge::Bottom), (QVector<TabId>{first, second}));
        QCOMPARE(manager.model().windows().size(), 1);
        QCOMPARE(manager.model().group(manager.model().groupForTab(second))->location, GroupLocation::AutoHide);
        QCOMPARE(workspace.content(manager.model().tab(second)->activePane), page.data());
        QTRY_VERIFY(dock->rail(Edge::Bottom) && dock->rail(Edge::Bottom)->buttons().size() == 2);

        // Pinning the tab takes it off the rail; the last one removes the rail.
        QVERIFY(manager.pinTab(second, true));
        QTRY_COMPARE(dock->rail(Edge::Bottom)->buttons().size(), 1);
        QVERIFY(manager.pinTab(first, true));
        QTRY_VERIFY(!dock->rail(Edge::Bottom));
    }

    // A sidebar panel on any edge shows only its chosen tab, without a
    // strip; its pin button pins that tab alone with the same content and
    // closes the panel. The pinned group offers its tab list and unpin
    // actions.
    void aPanelShowsOnlyItsTabAndPinsOnlyThatTab_data()
    {
        QTest::addColumn<int>("edge");
        QTest::newRow("left") << int(Edge::Left);
        QTest::newRow("right") << int(Edge::Right);
        QTest::newRow("top") << int(Edge::Top);
        QTest::newRow("bottom") << int(Edge::Bottom);
    }
    void aPanelShowsOnlyItsTabAndPinsOnlyThatTab()
    {
        QFETCH(int, edge); const auto side = Edge(edge);
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, named(QStringLiteral("Center")));
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        QVERIFY(manager.moveTabToEdge(a, side));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a)));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QVERIFY(manager.activateTab(a));
        QTRY_VERIFY(dock->peek());
        QCOMPARE(dock->peekTab(), a);
        auto* aContent = workspace.content(manager.model().tab(a)->activePane);
        QTRY_VERIFY(shownIn(aContent, quickWindow));
        QVERIFY(aContent->width() > 120); QVERIFY(aContent->height() > 80);
        QVERIFY(!shownIn(workspace.content(manager.model().tab(b)->activePane), quickWindow));
        QVERIFY(dock->peek()->findChildren<quick::TabBarItem*>().isEmpty());
        quick::ButtonItem* pin = nullptr;
        for (auto* button : dock->peek()->findChildren<quick::ButtonItem*>())
            if (button->toolTip() == QCoreApplication::translate("WindowSystem", "Pin and reserve layout space")) pin = button;
        QVERIFY(pin);
        QTest::mouseClick(quickWindow, Qt::LeftButton, {}, pin->mapToScene(pin->boundingRect().center()).toPoint());
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(a))->location, GroupLocation::Pinned);
        QCOMPARE(manager.model().group(manager.model().groupForTab(b))->location, GroupLocation::AutoHide);
        QTRY_VERIFY(!dock->peek());
        QTRY_VERIFY(dock->rail(side) && dock->rail(side)->buttons().size() == 1);
        QCOMPARE(dock->rail(side)->buttons().first()->tab(), b);
        QCOMPARE(workspace.content(manager.model().tab(a)->activePane), aContent);
        QTRY_VERIFY(shownIn(aContent, quickWindow));
        auto* pinned = dock->group(manager.model().groupForTab(a)); QVERIFY(pinned);
        QVERIFY(pinned->findChild<quick::ButtonItem*>(QStringLiteral("TabListButton")));
        for (const auto* tip : {"Unpin current tab", "Unpin all sidebar tabs"}) {
            bool found = false;
            for (auto* button : pinned->findChildren<quick::ButtonItem*>())
                found |= button->isVisible() && button->toolTip() == QCoreApplication::translate("WindowSystem", tip);
            QVERIFY2(found, tip);
        }
        QVERIFY(manager.model().validate().ok);
    }

    // The rail's pin-all pins every tab on its side; on the pinned group,
    // unpin current returns only the active tab and unpin all every tab.
    void pinAndUnpinActionsReachTheirTabs()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, named(QStringLiteral("Center")));
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        QVERIFY(manager.moveTabToEdge(a, Edge::Left));
        const auto group = manager.model().groupForTab(a);
        QVERIFY(manager.moveTab(b, group));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const auto action = [&](QQuickItem* in, const char* tip) -> quick::ButtonItem* {
            for (auto* button : in->findChildren<quick::ButtonItem*>())
                if (button->isVisible() && button->toolTip() == QCoreApplication::translate("WindowSystem", tip)) return button;
            return nullptr;
        };
        const auto click = [&](quick::ButtonItem* button) {
            QTest::mouseClick(quickWindow, Qt::LeftButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
        };
        const auto location = [&](TabId tab) { return manager.model().group(manager.model().groupForTab(tab))->location; };
        QTRY_VERIFY(dock->rail(Edge::Left));
        auto* pinAll = action(dock->rail(Edge::Left), "Pin all sidebar tabs");
        QVERIFY(pinAll);
        click(pinAll);
        QTRY_COMPARE(location(a), GroupLocation::Pinned);
        QCOMPARE(location(b), GroupLocation::Pinned);
        QTRY_VERIFY(!dock->rail(Edge::Left));
        QVERIFY(manager.activateTab(a));
        QTRY_VERIFY(dock->group(manager.model().groupForTab(a)));
        auto* unpin = action(dock->group(manager.model().groupForTab(a)), "Unpin current tab");
        QVERIFY(unpin);
        QVERIFY(action(dock->group(manager.model().groupForTab(a)), "Unpin all sidebar tabs"));
        click(unpin);
        QTRY_COMPARE(location(a), GroupLocation::AutoHide);
        QCOMPARE(location(b), GroupLocation::Pinned);
        QVERIFY(manager.pinTab(a, true));
        QTRY_VERIFY(dock->group(manager.model().groupForTab(a)));
        QTRY_VERIFY(action(dock->group(manager.model().groupForTab(a)), "Unpin all sidebar tabs"));
        click(action(dock->group(manager.model().groupForTab(a)), "Unpin all sidebar tabs"));
        QTRY_COMPARE(location(a), GroupLocation::AutoHide);
        QCOMPARE(location(b), GroupLocation::AutoHide);
        QTRY_VERIFY(dock->rail(Edge::Left) && dock->rail(Edge::Left)->buttons().size() == 2);
        QVERIFY(manager.model().validate().ok);
    }

    // A pinned region set to an extent keeps it when it is unpinned and
    // pinned again, when another group changes and when the window resizes.
    void aPinnedRegionKeepsTheExtentItWasGiven()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Extent"), QSize(1100, 760)});
        const auto side = manager.addTab(window, named(QStringLiteral("Side")));
        const auto central = manager.addTab(window, named(QStringLiteral("Central")));
        QVERIFY(manager.moveTabToEdge(side, Edge::Left, true));
        const auto group = manager.model().groupForTab(side);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{QStringLiteral("group"), group}, {QStringLiteral("extent"), 347}}, window));
        QVERIFY(manager.pinTab(side, false)); QVERIFY(manager.pinTab(side, true));
        QCOMPARE(manager.model().groupForTab(side), group);
        QTRY_COMPARE(dock->groupRect(group).width(), 347);
        QVERIFY(!manager.addTab(window, named(QStringLiteral("Another")), manager.model().groupForTab(central)).isNull());
        QTRY_COMPARE(dock->groupRect(group).width(), 347);
        quickWindow->resize(1440, 920);
        QTRY_COMPARE(quickWindow->width(), 1440);
        QTRY_COMPARE(dock->groupRect(group).width(), 347);
        QVERIFY(manager.pinTab(side, false)); QVERIFY(manager.pinTab(side, true));
        QTRY_COMPARE(dock->groupRect(group).width(), 347);
        QCOMPARE(manager.model().group(group)->edgeExtent, 347);
    }

    // Moving the divider inside a pinned region resizes only its two groups;
    // the center and the region on the opposite edge stay where they are.
    void aNestedPinnedDividerMovesOnlyItsOwnRegion_data()
    {
        QTest::addColumn<int>("edge");
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            QTest::newRow(qPrintable(QString::number(int(edge)))) << int(edge);
    }
    void aNestedPinnedDividerMovesOnlyItsOwnRegion()
    {
        QFETCH(int, edge); const auto side = Edge(edge);
        const bool across = side == Edge::Left || side == Edge::Right;
        const auto opposite = side == Edge::Left ? Edge::Right : side == Edge::Right ? Edge::Left
            : side == Edge::Top ? Edge::Bottom : Edge::Top;
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Nested"), QSize(1100, 760)});
        const auto central = manager.addTab(window, named(QStringLiteral("Central")));
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        const auto other = manager.addTab(window, named(QStringLiteral("Other")));
        QVERIFY(manager.moveTabToEdge(first, side, true));
        QVERIFY(manager.moveTab(second, manager.model().groupForTab(first), across ? Placement::Bottom : Placement::Right));
        QVERIFY(manager.moveTabToEdge(other, opposite, true));
        const auto& model = manager.model();
        const auto tree = model.pinnedLayout(window, side); QVERIFY(tree); QVERIFY(!tree->isLeaf());
        const auto firstGroup = model.groupForTab(first), secondGroup = model.groupForTab(second);
        const auto centralGroup = model.groupForTab(central), otherGroup = model.groupForTab(other);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(!dock->groupRect(secondGroup).isEmpty());
        const auto firstRect = dock->groupRect(firstGroup), secondRect = dock->groupRect(secondGroup);
        const auto centralRect = dock->groupRect(centralGroup), otherRect = dock->groupRect(otherGroup);
        const auto length = [&](QRect rect) { return across ? rect.height() : rect.width(); };
        auto* splits = dock->findChild<quick::SplitTreeItem*>();
        QVERIFY(splits);
        const auto divider = splits->dividerRect(tree->id);
        QVERIFY(!divider.isEmpty());
        const QPoint grab = splits->mapToScene(QPointF(divider.center())).toPoint();
        const QPoint delta = across ? QPoint(0, 40) : QPoint(40, 0);
        QTest::mousePress(quickWindow, Qt::LeftButton, Qt::NoModifier, grab);
        QTest::mouseMove(quickWindow, grab + delta);
        QTest::mouseRelease(quickWindow, Qt::LeftButton, Qt::NoModifier, grab + delta);
        QTRY_COMPARE(length(dock->groupRect(firstGroup)), length(firstRect) + 40);
        QCOMPARE(length(dock->groupRect(secondGroup)), length(secondRect) - 40);
        QCOMPARE(dock->groupRect(centralGroup), centralRect);
        QCOMPARE(dock->groupRect(otherGroup), otherRect);
        const auto saved = model.pinnedLayout(window, side);
        QCOMPARE(saved->id, tree->id); QVERIFY(saved->ratio > tree->ratio);
        QVERIFY(model.validate());
    }

    // Dragging the divider between central groups, and the one between two
    // panes of a tab, changes the ratio of that same split and keeps every
    // content; resizing the window in between replaces nothing.
    void centralAndPaneDividersKeepTheirSplitsAndContent_data()
    {
        QTest::addColumn<bool>("stacked");
        QTest::newRow("side-by-side") << false;
        QTest::newRow("stacked") << true;
    }
    void centralAndPaneDividersKeepTheirSplitsAndContent()
    {
        QFETCH(bool, stacked);
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Dividers"), QSize(1100, 760)});
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto firstPane = manager.model().tab(first)->activePane;
        const auto secondPane = manager.splitPane(first, firstPane, Placement::Right);
        QVERIFY(!secondPane.isNull());
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTab(second, manager.model().groupForTab(first), stacked ? Placement::Bottom : Placement::Right));
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const QPointer<QQuickItem> firstContent = workspace.content(firstPane), paneContent = workspace.content(secondPane);
        const QPointer<QQuickItem> secondContent = workspace.content(manager.model().tab(second)->activePane);
        QTRY_VERIFY(shownIn(firstContent, quickWindow) && shownIn(paneContent, quickWindow) && shownIn(secondContent, quickWindow));
        const auto& model = manager.model();
        const auto drag = [&](QUuid node, QPoint delta) {
            for (auto* splits : dock->findChildren<quick::SplitTreeItem*>()) {
                const auto divider = splits->dividerRect(node);
                if (divider.isEmpty()) continue;
                const QPoint grab = splits->mapToScene(QPointF(divider.center())).toPoint();
                QTest::mousePress(quickWindow, Qt::LeftButton, Qt::NoModifier, grab);
                QTest::mouseMove(quickWindow, grab + delta);
                QTest::mouseRelease(quickWindow, Qt::LeftButton, Qt::NoModifier, grab + delta);
                return true;
            }
            return false;
        };
        const auto keepsContent = [&] {
            return workspace.content(firstPane) == firstContent && workspace.content(secondPane) == paneContent
                && workspace.content(model.tab(second)->activePane) == secondContent
                && shownIn(firstContent, quickWindow) && shownIn(paneContent, quickWindow) && shownIn(secondContent, quickWindow);
        };
        const auto central = model.window(window)->central;
        QVERIFY(central && !central->isLeaf());
        const auto centralRatio = central->ratio;
        QVERIFY(drag(central->id, stacked ? QPoint(0, 45) : QPoint(45, 0)));
        QTRY_VERIFY(model.window(window)->central->ratio > centralRatio);
        QCOMPARE(model.window(window)->central->id, central->id);
        QVERIFY(keepsContent());
        quickWindow->resize(quickWindow->width() - 100, quickWindow->height() - 80);
        QTRY_COMPARE(quickWindow->width(), 1000);
        QVERIFY(keepsContent());
        const auto panes = model.tab(first)->panes;
        QVERIFY(panes && !panes->isLeaf());
        const auto paneRatio = panes->ratio;
        QVERIFY(drag(panes->id, QPoint(30, 0)));
        QTRY_VERIFY(model.tab(first)->panes->ratio > paneRatio);
        QCOMPARE(model.tab(first)->panes->id, panes->id);
        QVERIFY(keepsContent());
        QVERIFY(model.validate());
    }

    // A callback run from inside a layout pass - the notice that a dragged
    // region saved its extent, or the resize of the content itself - may
    // close the window, take the manager away or rebuild the layout. The rest
    // carries on safely and other content keeps its identity.
    void layoutCallbacksMayReplaceTheirOwningWindow_data()
    {
        QTest::addColumn<QString>("trigger");
        QTest::addColumn<int>("edge");
        QTest::addColumn<QString>("mutation");
        const QVector<QPair<QString, Edge>> triggers{{QStringLiteral("extent-saved"), Edge::Left},
            {QStringLiteral("content-resized"), Edge::Left}, {QStringLiteral("content-resized"), Edge::Top}};
        for (const auto& [trigger, edge] : triggers)
            for (const auto* mutation : {"destroy-manager", "close-window", "new-group", "split-pane"})
                QTest::addRow("%s-%s-%s", qPrintable(trigger), edge == Edge::Left ? "left" : "top", mutation)
                    << trigger << int(edge) << QString::fromLatin1(mutation);
    }
    void layoutCallbacksMayReplaceTheirOwningWindow()
    {
        QFETCH(QString, trigger); QFETCH(int, edge); QFETCH(QString, mutation);
        const auto side = Edge(edge);
        auto manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
        auto workspace = std::make_unique<QuickWorkspace>(*manager);
        QPointer<WindowManager> owner(manager.get());
        QPointer<ResizeCallbackItem> watched;
        workspace->setContentFactory([&](const TabOptions& options, PaneId) -> QQuickItem* {
            if (options.title != QLatin1String("Watched")) return new QQuickItem;
            auto* item = new ResizeCallbackItem; watched = item; return item;
        });
        const auto id = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Owner"), QSize(1000, 700)});
        const auto survivor = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Survivor"), QSize(600, 400)});
        const auto kept = manager->addTab(survivor, named(QStringLiteral("Kept")));
        const auto central = manager->addTab(id, named(QStringLiteral("Central")));
        const auto tab = manager->addTab(id, named(QStringLiteral("Watched")));
        const auto pane = manager->model().tab(tab)->activePane;
        const auto keptPane = manager->model().tab(kept)->activePane;
        QVERIFY(manager->moveTabToEdge(tab, side, true));
        const auto group = manager->model().groupForTab(tab);
        QTRY_VERIFY(workspace->window(id) && workspace->window(survivor));
        QPointer<QQuickWindow> view = workspace->window(id);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(watched && shownIn(watched, view));
        QTRY_VERIFY(workspace->content(keptPane));
        QPointer<QQuickItem> keptContent = workspace->content(keptPane);
        QPointer<QQuickItem> original = watched.data();

        bool handled = false, changed = false; QPair<TabId, PaneId> created; QJsonObject afterCallback;
        const auto mutate = [&] {
            if (handled) return;
            handled = true;
            if (mutation == QLatin1String("destroy-manager")) { workspace.reset(); manager.reset(); return; }
            if (mutation == QLatin1String("close-window")) changed = manager->requestCloseWindow(id);
            else if (mutation == QLatin1String("split-pane")) {
                created.second = manager->splitPane(tab, pane, Placement::Bottom); changed = !created.second.isNull();
            } else {
                created.first = manager->addTabToNewGroup(id, named(QStringLiteral("New")), group, Placement::Right);
                changed = !created.first.isNull();
            }
            afterCallback = manager->model().toJson();
        };
        QPoint dragged;
        if (trigger == QLatin1String("extent-saved")) {
            const auto pinnedRect = dock->groupRect(group);
            const auto centerRect = dock->groupRect(manager->model().groupForTab(central));
            const QPoint grab((pinnedRect.right() + centerRect.left()) / 2, centerRect.center().y());
            QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, grab);
            // Only the save while dragging, not the press, runs the callback.
            connect(manager.get(), &WindowManager::layoutChanged, this, mutate);
            dragged = grab + QPoint(50, 0);
            QTest::mouseMove(view, dragged);
        } else {
            watched->resized = mutate;
            // The pinned region runs along the window: growing the window
            // that way resizes its content during the layout.
            view->resize(view->size() + (side == Edge::Left ? QSize(0, 80) : QSize(120, 0)));
        }
        QTRY_VERIFY(handled);
        // Nothing the interrupted pass still does may undo the callback's edit.
        if (owner) QCOMPARE(manager->model().toJson(), afterCallback);
        if (trigger == QLatin1String("extent-saved") && view)
            QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, dragged);
        if (mutation == QLatin1String("destroy-manager")) {
            QVERIFY(!owner);
            QTRY_VERIFY(!view); QTRY_VERIFY(!original); QTRY_VERIFY(!keptContent);
            return;
        }
        QVERIFY(owner); QVERIFY(changed);
        QCOMPARE(workspace->content(keptPane), keptContent.data()); QVERIFY(keptContent);
        if (mutation == QLatin1String("close-window")) {
            QVERIFY(!manager->model().window(id)); QVERIFY(manager->model().window(survivor));
            QTRY_VERIFY(!view); QTRY_VERIFY(!original);
        } else {
            QCOMPARE(workspace->content(pane), original.data());
            if (mutation == QLatin1String("split-pane")) {
                QCOMPARE(manager->model().tabForPane(created.second), tab);
                QTRY_VERIFY(shownIn(workspace->content(created.second), view));
            } else {
                const auto* record = manager->model().group(manager->model().groupForTab(created.first));
                QVERIFY(record); QCOMPARE(record->location, GroupLocation::Pinned); QCOMPARE(record->edge, side);
                QCOMPARE(manager->model().centralGroups(id), QVector<GroupId>{manager->model().groupForTab(central)});
                QTRY_VERIFY(shownIn(workspace->content(manager->model().tab(created.first)->activePane), view));
            }
            QTRY_VERIFY(shownIn(original, view));
        }
        QVERIFY(manager->model().validate());
    }

    // Any set of rails shares the corners without overlapping: the bottom
    // rail spans the window, the side rails stop above it, the top rail
    // runs between them; each all-pin action stays inside its own rail and
    // the groups stay inside what the rails leave. Hiding the sidebars
    // gives the groups the whole area; showing them puts the rails back.
    void railsShareTheCornersInEveryCombination_data()
    {
        QTest::addColumn<int>("edges");
        for (int mask = 0; mask < 16; ++mask)
            QTest::newRow(qPrintable(QStringLiteral("edges-%1").arg(mask, 4, 2, QChar('0')))) << mask;
    }
    void railsShareTheCornersInEveryCombination()
    {
        QFETCH(int, edges);
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, named(QStringLiteral("Central")));
        const QVector<Edge> all{Edge::Left, Edge::Right, Edge::Top, Edge::Bottom};
        for (int index = 0; index < all.size(); ++index) if (edges & (1 << index)) {
            const auto tab = manager.addTab(window, named(QStringLiteral("Edge %1").arg(index)));
            QVERIFY(manager.moveTabToEdge(tab, all[index]));
        }
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_COMPARE(dock->edgeBarRects().size(), qPopulationCount(uint(edges)));
        const auto bars = dock->edgeBarRects();
        const auto area = dock->globalRect();
        for (int index = 0; index < all.size(); ++index) QCOMPARE(bars.contains(all[index]), bool(edges & (1 << index)));
        for (const auto edge : {Edge::Left, Edge::Right}) if (bars.contains(edge)) {
            const auto bar = bars[edge];
            QCOMPARE(edge == Edge::Left ? bar.left() : bar.right(), edge == Edge::Left ? area.left() : area.right());
            QCOMPARE(bar.top(), area.top());
            if (bars.contains(Edge::Bottom)) QVERIFY(bar.bottom() < bars[Edge::Bottom].top());
            else QCOMPARE(bar.bottom(), area.bottom());
        }
        if (bars.contains(Edge::Top)) {
            const auto top = bars[Edge::Top];
            QCOMPARE(top.top(), area.top());
            if (bars.contains(Edge::Left)) QVERIFY(top.left() > bars[Edge::Left].right()); else QCOMPARE(top.left(), area.left());
            if (bars.contains(Edge::Right)) QVERIFY(top.right() < bars[Edge::Right].left()); else QCOMPARE(top.right(), area.right());
        }
        if (bars.contains(Edge::Bottom)) {
            const auto bottom = bars[Edge::Bottom];
            QCOMPARE(bottom.bottom(), area.bottom());
            QCOMPARE(bottom.left(), area.left()); QCOMPARE(bottom.right(), area.right());
        }
        for (auto first = bars.cbegin(); first != bars.cend(); ++first)
            for (auto second = bars.cbegin(); second != bars.cend(); ++second)
                if (first.key() != second.key()) QVERIFY(!first.value().intersects(second.value()));
        for (auto bar = bars.cbegin(); bar != bars.cend(); ++bar) {
            quick::ButtonItem* pinAll = nullptr;
            for (auto* button : dock->rail(bar.key())->findChildren<quick::ButtonItem*>())
                if (button->toolTip() == QCoreApplication::translate("WindowSystem", "Pin all sidebar tabs")) pinAll = button;
            QVERIFY(pinAll);
            const QRect button(pinAll->mapToGlobal(QPointF()).toPoint(), pinAll->size().toSize());
            QVERIFY(bar.value().contains(button));
            for (auto other = bars.cbegin(); other != bars.cend(); ++other)
                if (other.key() != bar.key()) QVERIFY(!button.adjusted(-1, -1, 1, 1).intersects(other.value()));
        }
        QRect free = area;
        if (bars.contains(Edge::Left)) free.setLeft(bars[Edge::Left].right() + 1);
        if (bars.contains(Edge::Right)) free.setRight(bars[Edge::Right].left() - 1);
        if (bars.contains(Edge::Top)) free.setTop(bars[Edge::Top].bottom() + 1);
        if (bars.contains(Edge::Bottom)) free.setBottom(bars[Edge::Bottom].top() - 1);
        QVERIFY(free.contains(dock->centralRectGlobal()));
        QVERIFY(manager.setSideBarsVisible(window, false));
        QTRY_VERIFY(dock->edgeBarRects().isEmpty());
        QVERIFY(area.contains(dock->centralRectGlobal()));
        if (edges) QTRY_VERIFY(!free.contains(dock->centralRectGlobal()));
        QVERIFY(manager.setSideBarsVisible(window, true));
        QTRY_COMPARE(dock->edgeBarRects(), bars);
        QTRY_VERIFY(free.contains(dock->centralRectGlobal()));
    }

    void unpinRepinRestoresTheOriginalGroupAndContentPointers()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        const auto aPane = manager.model().tab(a)->activePane;
        const auto bPane = manager.model().tab(b)->activePane;
        QTRY_VERIFY(workspace.content(aPane) && workspace.content(bPane));
        auto* aContent = workspace.content(aPane); auto* bContent = workspace.content(bPane);
        QVERIFY(manager.moveTabToEdge(a, Edge::Right, true));
        const auto group = manager.model().groupForTab(a);
        QVERIFY(manager.moveTab(b, group));
        QVERIFY(manager.pinTab(a, false));
        QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{b}));
        QVERIFY(manager.pinEdge(window, Edge::Right, false));
        QVERIFY(manager.pinTab(b, true)); QVERIFY(manager.pinTab(a, true));
        QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{a, b}));
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(workspace.content(aPane), aContent); QCOMPARE(workspace.content(bPane), bContent);
        QVERIFY(manager.model().validate().ok);
    }

    void sideBarReorderCommandsKeepLiveContent()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        const auto c = manager.addTab(window, named(QStringLiteral("C")));
        const auto pane = manager.model().tab(a)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        auto* aContent = workspace.content(pane);
        QVERIFY(manager.moveTabToEdge(a, Edge::Left));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a)));
        QVERIFY(manager.moveTabToEdge(c, Edge::Left));
        QVERIFY(manager.activateTab(a));
        const auto order = [&] { return manager.model().autoHiddenTabs(window, Edge::Left); };
        const auto step = [&](const char* command, const QVector<TabId>& expected) {
            return manager.execute(QString::fromLatin1(command), {}, window) && order() == expected;
        };
        QVERIFY(step("workspace.reorderTab.previous", {b, c, a}));
        QVERIFY(step("workspace.reorderTab.next", {a, b, c}));
        QVERIFY(step("workspace.reorderTab.next", {b, a, c}));
        QVERIFY(step("workspace.reorderTab.next", {b, c, a}));
        QVERIFY(step("workspace.reorderTab.next", {a, b, c}));
        QVERIFY(step("workspace.reorderTab.previous", {b, c, a}));
        QVERIFY(step("workspace.reorderTab.previous", {b, a, c}));
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(workspace.content(pane), aContent);
        QCOMPARE(manager.commands().find(QStringLiteral("workspace.reorderTab.previous"))->shortcut, QKeySequence(QStringLiteral("Ctrl+Shift+PgUp")));
        QCOMPARE(manager.commands().find(QStringLiteral("workspace.reorderTab.next"))->shortcut, QKeySequence(QStringLiteral("Ctrl+Shift+PgDown")));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->setFlag(Qt::WindowStaysOnTopHint); view->show();
        QVERIFY(QTest::qWaitForWindowExposed(view));
        QTest::keyClick(view, Qt::Key_PageDown, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(order(), (QVector<TabId>{b, c, a}));
        QTest::keyClick(view, Qt::Key_PageUp, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(order(), (QVector<TabId>{b, a, c}));
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(workspace.content(pane), aContent);
        QVERIFY(manager.model().validate().ok);
    }

    void theHeaderRowControlsItsWindow()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto kept = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Kept"), QSize(640, 420)});
        manager.addTab(kept, named(QStringLiteral("Kept")));
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Header"), QSize(640, 420)});
        manager.addTab(window, named(QStringLiteral("Only")));
        QTRY_VERIFY(workspace.window(window));
        QPointer<QQuickWindow> quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow.data()));
        // As the Widgets window: the system title leads with the active tab.
        QTRY_COMPARE(quickWindow->title(), QStringLiteral("Only — Header"));
        // Joined tab shapes are drawn aliased and rely on multisampling.
        QCOMPARE(quickWindow->format().samples(), 4);
        auto* chrome = quickWindow->contentItem()->findChild<quick::WindowChromeItem*>();
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        auto* toolbars = quickWindow->contentItem()->findChild<quick::CommandStripHostItem*>();
        QVERIFY(chrome && dock && toolbars);
        // The dock fills the window between the top toolbar area and the
        // bottom toolbars and status bar, also after the window changes state.
        auto* status = quickWindow->contentItem()->findChild<quick::StatusBarItem*>();
        QVERIFY(status);
        const auto dockFillsTheBody = [&] {
            const auto* bottom = toolbars->bottomArea();
            const int below = (bottom->isVisible() ? qCeil(bottom->implicitHeight()) : 0)
                + (status->isVisible() ? qCeil(status->implicitHeight()) : 0);
            return toolbars->height() > 0 && dock->y() == toolbars->y() + toolbars->height()
                && dock->y() + dock->height() == quickWindow->height() - below;
        };
        QTRY_VERIFY(dockFillsTheBody());
        // The buttons sit at the right edge: minimize, maximize, close.
        const auto button = [chrome](const QString& role) -> QQuickItem* {
            for (auto* item : chrome->captionContent()->childItems())
                if (item->property("role").toString() == role) return item;
            return nullptr;
        };
        auto* close = button(QStringLiteral("close"));
        auto* maximize = button(QStringLiteral("maximize"));
        QVERIFY(close && maximize);
        QCOMPARE(qRound(close->mapToScene(close->boundingRect().topRight()).x()), quickWindow->width());
        QCOMPARE(qRound(maximize->mapToScene(maximize->boundingRect().topRight()).x()), qRound(close->mapToScene({}).x()));
        const auto click = [&](const QQuickItem* item) {
            QTest::mouseClick(quickWindow, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
        };
        click(maximize);
        QTRY_VERIFY(quickWindow->windowStates() & Qt::WindowMaximized);
        QTRY_VERIFY(dockFillsTheBody());
        click(maximize);
        QTRY_VERIFY(!(quickWindow->windowStates() & Qt::WindowMaximized));
        click(close);
        QTRY_VERIFY(!manager.model().window(window));
        QTRY_VERIFY(!quickWindow);
        QVERIFY(workspace.window(kept));
    }

    void windowRequestsReachTheQuickWindows()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow(WindowKind::Workbench, {QStringLiteral("First"), QSize(420, 300)});
        const auto firstTab = manager.addTab(first, named(QStringLiteral("One")));
        const auto second = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Second"), QSize(420, 300)});
        const auto secondTab = manager.addTab(second, named(QStringLiteral("Two")));
        QTRY_VERIFY(workspace.window(first) && workspace.window(second));
        auto* one = workspace.window(first);
        auto* two = workspace.window(second);
        two->setPosition(one->frameGeometry().topRight() + QPoint(40, 0));
        QVERIFY(QTest::qWaitForWindowExposed(one) && QTest::qWaitForWindowExposed(two));

        // Showing a minimized window brings it back in front and active.
        one->showMinimized();
        QTRY_VERIFY(one->windowStates() & Qt::WindowMinimized);
        QVERIFY(manager.activateWindow(first));
        QTRY_VERIFY(!(one->windowStates() & Qt::WindowMinimized));
        QTRY_VERIFY(one->isActive());
        QCOMPARE(manager.context().window, first);
        QCOMPARE(manager.context().tab, firstTab);

        // The window cycle goes to the next shown window and back.
        QVERIFY(manager.execute(QStringLiteral("window.focusNext.all")));
        QTRY_VERIFY(two->isActive());
        QCOMPARE(manager.context().window, second);
        QCOMPARE(manager.context().tab, secondTab);
        QVERIFY(manager.execute(QStringLiteral("window.focusNext.all")));
        QTRY_VERIFY(one->isActive());
        QCOMPARE(manager.context().window, first);

        // A minimized window is left out, and a window the user turns to
        // becomes the current one.
        one->showMinimized();
        QTRY_VERIFY(one->windowStates() & Qt::WindowMinimized);
        two->requestActivate();
        QTRY_COMPARE(manager.context().window, second);
        QVERIFY(manager.execute(QStringLiteral("window.focusNext.all")));
        QCOMPARE(manager.context().window, second);
        QVERIFY(one->windowStates() & Qt::WindowMinimized);
        QVERIFY(manager.isWindowMinimized(first));

        // Scripts move, resize and read the state of a Quick window as they
        // did a Widgets one: the frame's position, the content's size.
        QVERIFY(manager.resizeWindow(second, QSize(500, 360)));
        QTRY_COMPARE(two->size(), QSize(500, 360));
        const QPoint place = two->frameGeometry().topLeft() + QPoint(30, 20);
        QVERIFY(manager.moveWindow(second, place));
        QTRY_COMPARE(two->frameGeometry().topLeft(), place);
        QVERIFY(!manager.isWindowMinimized(second) && !manager.isWindowMaximized(second));
        QVERIFY(!manager.moveWindow(WindowId::createUuid(), place));
        // The window state menu's commands reach the Quick window.
        QVERIFY(manager.execute(QStringLiteral("window.maximize"), {}, second));
        QTRY_VERIFY(manager.isWindowMaximized(second));
        QVERIFY(manager.execute(QStringLiteral("window.restore"), {}, second));
        QTRY_VERIFY(!manager.isWindowMaximized(second));
        QVERIFY(manager.execute(QStringLiteral("window.minimize"), {}, second));
        QTRY_VERIFY(manager.isWindowMinimized(second));
    }

    void viewModesShapeTheQuickWindow()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("View"), QSize(640, 420)});
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a), Placement::Right));
        const auto left = manager.model().groupForTab(a), right = manager.model().groupForTab(b);
        const auto top = manager.model().tab(a)->activePane;
        const auto bottom = manager.splitPane(a, top, Placement::Bottom);
        QVERIFY(!bottom.isNull());
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        auto* chrome = quickWindow->contentItem()->findChild<quick::WindowChromeItem*>();
        QTRY_VERIFY(dock->group(left) && dock->group(right));
        const auto shown = [&](PaneId pane) { return shownIn(workspace.content(pane), quickWindow); };

        // Tab bars follow their setting.
        QVERIFY(!dock->group(left)->stripRect().isEmpty());
        QVERIFY(manager.setTabBarsVisible(window, false));
        QTRY_VERIFY(dock->group(left)->stripRect().isEmpty() && dock->group(right)->stripRect().isEmpty());
        QVERIFY(manager.setTabBarsVisible(window, true));
        QTRY_VERIFY(!dock->group(left)->stripRect().isEmpty());

        // Window fullscreen keeps the layout.
        QVERIFY(manager.setViewMode(window, ViewMode::WindowFullscreen));
        QTRY_VERIFY(quickWindow->windowStates() & Qt::WindowFullScreen);
        QVERIFY(dock->group(left) && dock->group(right));

        // Group fullscreen shows only the active group.
        QVERIFY(manager.activateTab(b));
        QVERIFY(manager.setViewMode(window, ViewMode::GroupFullscreen));
        QTRY_VERIFY(!dock->group(left));
        QVERIFY(dock->group(right));
        QVERIFY(!shown(top));

        // Pane fullscreen shows only the active pane of the active tab.
        QVERIFY(manager.focusPane(a, bottom));
        QVERIFY(manager.setViewMode(window, ViewMode::PaneFullscreen));
        QTRY_VERIFY(shown(bottom));
        QVERIFY(!shown(top));
        QVERIFY(!dock->group(right));

        // Zen hides the header row and the strips.
        QVERIFY(manager.setZenMode(window, true));
        QTRY_VERIFY(!chrome->isVisible());
        QTRY_VERIFY(dock->group(left)->stripRect().isEmpty());

        // Back to normal: the window, both groups and both panes return.
        QVERIFY(manager.setViewMode(window, ViewMode::Normal));
        QTRY_VERIFY(!(quickWindow->windowStates() & Qt::WindowFullScreen));
        QTRY_VERIFY(chrome->isVisible() && dock->group(left) && dock->group(right));
        QTRY_VERIFY(shown(top) && shown(bottom));
        QVERIFY(!dock->group(left)->stripRect().isEmpty());

        // Leaving full screen some other way ends the view mode.
        QVERIFY(manager.setViewMode(window, ViewMode::WindowFullscreen));
        QTRY_VERIFY(quickWindow->windowStates() & Qt::WindowFullScreen);
        quickWindow->showNormal();
        QTRY_COMPARE(manager.viewMode(window), ViewMode::Normal);

        // A window with one tab hides its strip when the behavior says so.
        auto behavior = manager.behavior(); behavior.hideSingleTabFloating = true; manager.setBehavior(behavior);
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Single"), QSize(320, 240)}, window);
        const auto single = manager.addTab(floating, named(QStringLiteral("Single")));
        QTRY_VERIFY(workspace.window(floating));
        auto* floatingDock = workspace.window(floating)->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(floatingDock->group(manager.model().groupForTab(single)));
        QTRY_VERIFY(floatingDock->group(manager.model().groupForTab(single))->stripRect().isEmpty());

        // Titles name the active tab, and a floating window says what it is.
        QTRY_COMPARE(workspace.window(floating)->title(), QStringLiteral("Single — Single · Floating window"));
        QVERIFY(manager.renameTab(single, QStringLiteral("Renamed")));
        QTRY_COMPARE(workspace.window(floating)->title(), QStringLiteral("Renamed — Single · Floating window"));
        QVERIFY(manager.activateTab(a));
        QTRY_COMPARE(quickWindow->title(), QStringLiteral("A — View"));
    }

    void theLayoutSurvivesSavingAndRestoring()
    {
        QJsonObject saved;
        WindowId window;
        TabId first, second;
        QRect placed;
        {
            WindowManager manager(WindowManager::Presentation::External);
            QuickWorkspace workspace(manager);
            workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
            window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Saved"), QSize(560, 380)});
            first = manager.addTab(window, named(QStringLiteral("First")));
            second = manager.addTab(window, named(QStringLiteral("Second")));
            QTRY_VERIFY(workspace.window(window));
            auto* quickWindow = workspace.window(window);
            QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
            quickWindow->setGeometry(QRect(quickWindow->position() + QPoint(30, 20), QSize(600, 400)));
            QTRY_COMPARE(quickWindow->size(), QSize(600, 400));
            placed = quickWindow->geometry();
            saved = manager.saveLayout();
        }
        const auto windows = saved.value("windows").toArray();
        QCOMPARE(windows.size(), 1);
        QCOMPARE(windows.first().toObject().value("width").toInt(), 600);
        // A toolbar layout the Quick windows do not show yet is kept.
        auto record = windows.first().toObject();
        const QJsonObject strips{{"locked", true},
            {"rows", QJsonArray{QJsonValue(QJsonArray{QStringLiteral("menu"), QStringLiteral("workspace"), QStringLiteral("title"), QStringLiteral("caption-controls")})}},
            {"strips", QJsonObject{{"menu", QJsonObject{}}, {"workspace", QJsonObject{}}, {"title", QJsonObject{}}, {"caption-controls", QJsonObject{}}}}};
        QVERIFY(!record.contains("strips"));
        record.insert("strips", strips);
        saved.insert("windows", QJsonArray{record});

        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        int created = 0;
        workspace.setContentFactory([&created](const TabOptions&, PaneId) { ++created; return new QQuickItem; });
        const auto restored = manager.restoreLayout(saved);
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QCOMPARE(manager.model().orderedTabs(window), (QVector<TabId>{first, second}));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        QTRY_COMPARE(quickWindow->geometry(), placed);
        QTRY_COMPARE(created, 2);
        QCOMPARE(manager.saveLayout().value("windows").toArray().first().toObject().value("strips").toObject(), strips);
    }

    void shortcutsRunInTheirQuickWindow()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, named(QStringLiteral("Only")));
        WindowId ran;
        manager.commands().add({QStringLiteral("test.shortcut"), QStringLiteral("Run"), QStringLiteral("test"),
            QKeySequence(QStringLiteral("Ctrl+Shift+F7")), {},
            [&ran](const CommandContext& context) { ran = context.window; return true; }});
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        quickWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(quickWindow));
        QTest::keyClick(quickWindow, Qt::Key_F7, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(ran, window);
    }

    // Directional commands pick neighbours from the Quick window's geometry.
    void directionalCommandsReachTheNeighbourOnScreen()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto left = manager.addTab(window, named(QStringLiteral("Left")));
        const auto right = manager.addTab(window, named(QStringLiteral("Right")));
        QVERIFY(manager.moveTab(right, manager.model().groupForTab(left), Placement::Right));
        const auto leftGroup = manager.model().groupForTab(left), rightGroup = manager.model().groupForTab(right);
        const auto upper = manager.model().tab(left)->activePane;
        const auto lower = manager.splitPane(left, upper, Placement::Bottom);
        QVERIFY(manager.activateTab(left));
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        quickWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(quickWindow));
        const auto other = manager.model().tab(right)->activePane;
        QTRY_VERIFY(shownIn(workspace.content(lower), quickWindow) && shownIn(workspace.content(other), quickWindow));

        QVERIFY(manager.focusPane(left, lower));
        QTest::keyClick(quickWindow, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(manager.model().tab(left)->activePane, upper);
        QTest::keyClick(quickWindow, Qt::Key_Right, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(manager.model().window(window)->activeGroup, rightGroup);
        QTest::keyClick(quickWindow, Qt::Key_Left, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(manager.model().window(window)->activeGroup, leftGroup);

        QVERIFY(manager.execute(QStringLiteral("pane.swap.down"), {}, window));
        QCOMPARE(manager.model().panes(left), (QVector<PaneId>{lower, upper}));
        QVERIFY(manager.execute(QStringLiteral("group.swap.right"), {}, window));
        QCOMPARE(manager.model().centralGroups(window), (QVector<GroupId>{rightGroup, leftGroup}));
    }

    // The built-in split commands create their pane's content through the
    // Quick content factory, from their shortcuts as from any other entry.
    void splitShortcutsBuildQuickContent()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, named(QStringLiteral("Only")));
        const auto first = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        quickWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(quickWindow));
        QTRY_VERIFY(shownIn(workspace.content(first), quickWindow));
        const QPointer<QQuickItem> original = workspace.content(first);
        QSet<PaneId> known{first};
        for (const auto key : {Qt::Key_E, Qt::Key_O}) {
            QTest::keyClick(quickWindow, key, Qt::ControlModifier | Qt::ShiftModifier);
            const auto panes = manager.model().panes(tab);
            QCOMPARE(panes.size(), known.size() + 1);
            PaneId added;
            for (const auto pane : panes) if (!known.contains(pane)) added = pane;
            QCOMPARE(manager.model().tab(tab)->activePane, added);
            QTRY_VERIFY(shownIn(workspace.content(added), quickWindow));
            QVERIFY(shownIn(workspace.content(first), quickWindow));
            known.insert(added);
        }
        QCOMPARE(workspace.content(first), original.data());
    }

    void splitGroupCommandsSplitPinnedGroups_data()
    {
        QTest::addColumn<int>("edge");
        QTest::addColumn<int>("direction");
        for (const auto edge : {Edge::Left, Edge::Top, Edge::Right, Edge::Bottom})
            for (const auto placement : {Placement::Left, Placement::Top, Placement::Right, Placement::Bottom})
                QTest::addRow("edge-%d-split-%d", int(edge), int(placement)) << int(edge) << int(placement);
    }

    // A new group beside a pinned one stays pinned at the same edge, sits on
    // the requested side, and leaves the source's content in place.
    void splitGroupCommandsSplitPinnedGroups()
    {
        QFETCH(int, edge); QFETCH(int, direction);
        const auto side = Edge(edge); const auto placement = Placement(direction);
        const QString suffix = placement == Placement::Left ? QStringLiteral("left") : placement == Placement::Right ? QStringLiteral("right")
            : placement == Placement::Top ? QStringLiteral("up") : QStringLiteral("down");
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto central = manager.addTab(window, named(QStringLiteral("Central")));
        const auto target = manager.addTab(window, named(QStringLiteral("Pinned source")));
        const auto pane = manager.model().tab(target)->activePane;
        QVERIFY(manager.moveTabToEdge(target, side, true));
        const auto group = manager.model().groupForTab(target);
        QTRY_VERIFY(workspace.window(window));
        auto* quickWindow = workspace.window(window);
        quickWindow->resize(1100, 740);
        QVERIFY(QTest::qWaitForWindowExposed(quickWindow));
        QTRY_VERIFY(shownIn(workspace.content(pane), quickWindow));
        const QPointer<QQuickItem> original = workspace.content(pane);
        QVERIFY(manager.activateTab(target));
        QVERIFY(manager.execute(QStringLiteral("workspace.splitGroup.") + suffix, {}, window));
        const auto tree = manager.model().pinnedLayout(window, side);
        QVERIFY(tree); QVERIFY(!tree->isLeaf());
        GroupId created;
        for (const auto candidate : manager.model().window(window)->edgeGroups)
            if (candidate != group && manager.model().group(candidate)->location == GroupLocation::Pinned) created = candidate;
        QVERIFY(!created.isNull());
        QCOMPARE(manager.model().group(created)->edge, side);
        QCOMPARE(manager.model().centralGroups(window), QVector<GroupId>{manager.model().groupForTab(central)});
        const auto newPane = manager.model().tab(manager.model().group(created)->tabs.constFirst())->activePane;
        QTRY_VERIFY(shownIn(workspace.content(newPane), quickWindow));
        auto* dock = quickWindow->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(!dock->groupRect(created).isEmpty() && !dock->groupRect(group).isEmpty());
        const auto moved = dock->groupRect(created), source = dock->groupRect(group);
        switch (placement) {
        case Placement::Left: QVERIFY(moved.right() < source.left()); QCOMPARE(moved.top(), source.top()); QCOMPARE(moved.bottom(), source.bottom()); break;
        case Placement::Right: QVERIFY(moved.left() > source.right()); QCOMPARE(moved.top(), source.top()); QCOMPARE(moved.bottom(), source.bottom()); break;
        case Placement::Top: QVERIFY(moved.bottom() < source.top()); QCOMPARE(moved.left(), source.left()); QCOMPARE(moved.right(), source.right()); break;
        case Placement::Bottom: QVERIFY(moved.top() > source.bottom()); QCOMPARE(moved.left(), source.left()); QCOMPARE(moved.right(), source.right()); break;
        case Placement::Center: QFAIL("This test needs an explicit split direction.");
        }
        QCOMPARE(workspace.content(pane), original.data());
        QVERIFY(shownIn(original, quickWindow));
        QCOMPARE(manager.model().tab(target)->activePane, pane);
        QVERIFY(manager.model().validate());
    }

    // A closed tab leaves its strip as a label that fades out, in every
    // placement: it starts as the strip showed it, a selected tab with its
    // own anchor and no card body. The published frame keeps the label after
    // the strip itself is gone.
    void closedTabsLeaveTheirStripVisibly_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        for (const auto side : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
            QTest::newRow(qPrintable(QString::number(int(side)))) << side;
    }
    void closedTabsLeaveTheirStripVisibly()
    {
        QFETCH(TabBarPlacement, placement);
        if (!motionAnimationsEnabled()) QSKIP("System client-area animations are disabled");
        WindowManager manager(WindowManager::Presentation::External);
        auto appearance = manager.tabAppearance(); appearance.centralPlacement = placement;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(700, 500)});
        const auto removed = manager.addTab(window, named(QStringLiteral("Removed label")));
        manager.addTab(window, named(QStringLiteral("Remaining label")));
        manager.activateTab(removed);
        QTRY_VERIFY(workspace.window(window));
        QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
        QPointer<quick::GroupItem> group = groupOf(workspace.window(window));
        QVERIFY(group);
        auto& strip = group->tabBar()->controller();
        QTRY_COMPARE(strip.count(), 2);
        const auto frame = [&] { return strip.captureStripFrame(QGuiApplication::font(), Qt::LeftToRight); };
        QVERIFY(frame()->departures.isEmpty());

        QVERIFY(manager.closeTab(removed));
        // The workspace rebuilds the strip on its queued sync; run just that.
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(strip.count(), 1);
        const auto departed = frame();
        QCOMPARE(departed->departures.size(), 1); QCOMPARE(departed->departures.first().id, removed);
        const auto& label = departed->departures.first().label;
        QCOMPARE(label.state.title, QStringLiteral("Removed label"));
        QVERIFY(label.surface); QVERIFY(!label.surface->joined); QVERIFY(label.surface->body.isEmpty());
        QVERIFY(!label.state.elevationManaged); QCOMPARE(label.presence.opacity, qreal(1));
        QTRY_VERIFY_WITH_TIMEOUT(frame()->departures.isEmpty(), 1000);

        QVERIFY(manager.requestCloseWindow(window));
        QTRY_VERIFY(!group);
        QCOMPARE(label.state.title, QStringLiteral("Removed label")); QVERIFY(!label.parts.title.isEmpty());
    }

    void closingAWindowAsksTheManager()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto kept = manager.createWindow();
        manager.addTab(kept, named(QStringLiteral("Kept")));
        const auto closed = manager.createWindow();
        manager.addTab(closed, named(QStringLiteral("Closed")));
        QTRY_VERIFY(workspace.window(closed));
        QPointer<QQuickWindow> window = workspace.window(closed);
        QVERIFY(QTest::qWaitForWindowExposed(window.data()));

        window->close();
        QVERIFY(!manager.model().window(closed));
        QTRY_VERIFY(!window);
        QVERIFY(workspace.window(kept));
    }
    void zoomReachesOpenAndLaterWindowsKeepingTheirContent_data()
    {
        QTest::addColumn<int>("placement");
        QTest::newRow("top") << int(TabBarPlacement::Top);
        QTest::newRow("bottom") << int(TabBarPlacement::Bottom);
        QTest::newRow("left") << int(TabBarPlacement::Left);
        QTest::newRow("right") << int(TabBarPlacement::Right);
    }
    // Zooming rescales the open window's tabs at once, in the same window
    // with the same content; a window opened afterwards starts at that zoom,
    // and zooming back and forth returns to the first sizes.
    void zoomReachesOpenAndLaterWindowsKeepingTheirContent()
    {
        QFETCH(int, placement);
        InterfaceAppearanceController controller;
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        auto appearance = manager.tabAppearance(); appearance.centralPlacement = TabBarPlacement(placement);
        QVERIFY(manager.setTabAppearance(appearance));
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Test"), QSize(900, 600)});
        const auto tab = manager.addTab(window, named(QStringLiteral("A long enough tab")));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        const auto pane = manager.model().tab(tab)->activePane;
        QPointer<QQuickItem> content = workspace.content(pane); QVERIFY(content);
        quick::TabBarItem* bar = nullptr;
        QTRY_VERIFY((bar = view->contentItem()->findChild<quick::TabBarItem*>()));
        const auto icon = bar->controller().metrics().iconSize;
        const auto size = bar->controller().tabRect(0).size();
        auto value = controller.appearance(); value.zoomLevel = 1;
        QVERIFY(controller.setAppearance(value));
        QCOMPARE(workspace.window(window), view);
        QCOMPARE(workspace.content(pane), content.data());
        QTRY_VERIFY(bar->controller().metrics().iconSize > icon);
        const auto area = [](QSize value) { return value.width() * value.height(); };
        QTRY_VERIFY(area(bar->controller().tabRect(0).size()) > area(size));
        const auto second = manager.createWindow(WindowKind::Floating, {QStringLiteral("Second"), QSize(600, 400)}, window);
        manager.addTab(second, named(QStringLiteral("Second tab")));
        QTRY_VERIFY(workspace.window(second));
        quick::TabBarItem* secondBar = nullptr;
        QTRY_VERIFY((secondBar = workspace.window(second)->contentItem()->findChild<quick::TabBarItem*>()));
        QTRY_COMPARE(secondBar->controller().metrics().iconSize, bar->controller().metrics().iconSize);
        for (int step = 0; step < 8; ++step) {
            value.zoomLevel = 0.5; QVERIFY(controller.setAppearance(value));
            value.zoomLevel = 0; QVERIFY(controller.setAppearance(value));
        }
        QTRY_COMPARE(bar->controller().metrics().iconSize, icon);
        QTRY_COMPARE(bar->controller().tabRect(0).size(), size);
        QCOMPARE(workspace.window(window), view);
        QCOMPARE(workspace.content(pane), content.data());
    }
};

QTEST_MAIN(QuickWorkspaceTest)
#include "quick_workspace_test.moc"
