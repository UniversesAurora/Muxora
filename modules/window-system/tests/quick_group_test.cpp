// SPDX-License-Identifier: MIT
// Quick tab groups: how GroupItem and its QML views wire pointer/keyboard
// actions to WindowManager commands and TabAppearance/bar-visibility rules
// to the shown bars and pages. Internal TabBar layout and motion are covered
// in glass-ui's tab_bar_test.
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/qml_scene_component.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_tabs.hpp"
#include "support/test_main.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QWheelEvent>

#include <cmath>
#include <memory>

using namespace window_system;
using namespace window_system::quick;
using namespace quick_menu_test;

namespace {

class ClickablePage final : public QQuickItem {
public:
    ClickablePage() { setAcceptedMouseButtons(Qt::LeftButton); }
    int clicks = 0;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        ++clicks;
        event->accept();
    }
};

template <typename Predicate>
QQuickItem* findInGroupIf(const GroupItem* group, Predicate&& predicate)
{
    if (!group) return nullptr;
    const auto search = [&predicate](const auto& self, QQuickItem* item) -> QQuickItem* {
        if (predicate(item)) return item;
        for (auto* child : item->childItems())
            if (auto* found = self(self, child)) return found;
        return nullptr;
    };
    for (auto* root : {static_cast<QQuickItem*>(const_cast<GroupItem*>(group)), group->titlePlace()})
        if (auto* found = root ? search(search, root) : nullptr) return found;
    return nullptr;
}

QQuickItem* groupControl(QQuickWindow* view, const GroupItem* group, const QString& name)
{
    if (view) arrangeItems(view->contentItem());
    return findInGroupIf(group, [&name](const QQuickItem* item) { return item->objectName() == name; });
}

QQuickItem* groupAskButton(QQuickWindow* view, const GroupItem* group, GroupItem::Ask ask)
{
    if (view) arrangeItems(view->contentItem());
    return findInGroupIf(group, [ask](const QQuickItem* item) {
        const QVariant value = item->property("asks");
        return value.isValid() && value.toInt() == int(ask) && item->isVisible();
    });
}

QQuickItem* tabBarOf(QQuickWindow* view, const GroupItem* group)
{
    for (const auto* holderName : {"TabStrip", "TabSheet"}) {
        if (auto* holder = groupControl(view, group, QString::fromLatin1(holderName)))
            if (auto* bar = holder->property("bar").value<QQuickItem*>()) return bar;
    }
    return nullptr;
}

QQuickItem* settledTab(QQuickWindow* view, const GroupItem* group, QUuid id)
{
    return view && test::tabReady(group, id) ? test::tabItem(group, id) : nullptr;
}

QQuickItem* tabActionButton(QQuickItem* tab)
{
    if (!tab) return nullptr;
    const auto search = [](const auto& self, QQuickItem* parent) -> QQuickItem* {
        for (auto* child : parent->childItems()) {
            if (child->inherits("QQuickAbstractButton") && child->isVisible() && child->width() > 0) return child;
            if (auto* nested = self(self, child)) return nested;
        }
        return nullptr;
    };
    return search(search, tab);
}

QPoint sceneCenter(const QQuickItem* item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}

QRect globalItemRect(const QQuickItem* item)
{
    return QRectF(item->mapToGlobal(QPointF()), item->size()).toRect();
}

void sendWheel(QQuickWindow* view, QPoint scenePos, int angleY)
{
    const QPointF local(scenePos);
    QWheelEvent event(local, QPointF(view->mapToGlobal(scenePos)), {}, QPoint(0, angleY),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view, &event);
}

struct WorkspaceFixture {
    WindowManager manager;
    QuickWorkspace workspace{manager};

    WorkspaceFixture()
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new ClickablePage; });
    }

    WindowId openWindow(QSize size = QSize(860, 480), WindowKind kind = WindowKind::Workbench, WindowId owner = {})
    {
        return manager.createWindow(kind, {QStringLiteral("Tabs"), size}, owner);
    }

    TabId addTab(WindowId window, const QString& title, GroupId group = {})
    {
        return manager.addTab(window, {title, QStringLiteral("test"), {}}, group);
    }

    QQuickWindow* activateView(WindowId window) const
    {
        if (!QTest::qWaitFor([&] { return workspace.window(window) != nullptr; })) return nullptr;
        auto* view = workspace.window(window);
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) ? view : nullptr;
    }

    DockSurfaceItem* dock(WindowId window) const
    {
        auto* view = workspace.window(window);
        return view ? view->contentItem()->findChild<DockSurfaceItem*>() : nullptr;
    }

    ClickablePage* pageOf(TabId tab) const
    {
        const auto* record = manager.model().tab(tab);
        return record ? static_cast<ClickablePage*>(workspace.content(record->activePane)) : nullptr;
    }
};

TabBarPlacement oppositePlacement(TabBarPlacement side)
{
    switch (side) {
    case TabBarPlacement::Top: return TabBarPlacement::Bottom;
    case TabBarPlacement::Bottom: return TabBarPlacement::Top;
    case TabBarPlacement::Left: return TabBarPlacement::Right;
    case TabBarPlacement::Right: return TabBarPlacement::Left;
    }
    return side;
}

} // namespace

class QuickGroupTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*")));
    }

    // Central and pinned groups follow their own placement independently, and
    // in all four sides both the tabs and the active content take clicks.
    void everyPlacementKeepsTabsAndContentClickable_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::addColumn<bool>("pinned");
        QTest::newRow("central-top") << TabBarPlacement::Top << false;
        QTest::newRow("central-bottom") << TabBarPlacement::Bottom << false;
        QTest::newRow("central-left") << TabBarPlacement::Left << false;
        QTest::newRow("central-right") << TabBarPlacement::Right << false;
        QTest::newRow("pinned-bottom") << TabBarPlacement::Bottom << true;
        QTest::newRow("pinned-right") << TabBarPlacement::Right << true;
    }

    void everyPlacementKeepsTabsAndContentClickable()
    {
        QFETCH(TabBarPlacement, placement);
        QFETCH(bool, pinned);

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = pinned ? oppositePlacement(placement) : placement;
        appearance.pinnedPlacement = pinned ? placement : oppositePlacement(placement);
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({920, 480});
        TabId anchor;
        if (pinned) anchor = f.addTab(window, QStringLiteral("Center"));
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto second = f.addTab(window, QStringLiteral("Second"));
        if (pinned) {
            QVERIFY(f.manager.moveTabToEdge(first, Edge::Left, true));
            QVERIFY(f.manager.moveTab(second, f.manager.model().groupForTab(first)));
            QVERIFY(f.manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", f.manager.model().groupForTab(first)}, {"extent", 420}}, window));
        }
        Q_UNUSED(anchor);

        const auto groupId = f.manager.model().groupForTab(first);
        QVERIFY(f.manager.activateTab(first));
        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, first) && settledTab(view, group, second));

        const QRect bar = group->barRectGlobal();
        const QRect content = group->pageRectGlobal();
        QVERIFY(!bar.isEmpty());
        QVERIFY(!content.isEmpty());
        QVERIFY(!bar.intersects(content));
        switch (placement) {
        case TabBarPlacement::Top: QVERIFY(bar.bottom() <= content.top()); break;
        case TabBarPlacement::Bottom: QVERIFY(bar.top() >= content.bottom()); break;
        case TabBarPlacement::Left: QVERIFY(bar.right() <= content.left()); break;
        case TabBarPlacement::Right: QVERIFY(bar.left() >= content.right()); break;
        }

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, second)));
        QTRY_COMPARE(f.manager.model().group(groupId)->activeTab, second);
        QTRY_VERIFY(f.pageOf(second) && f.pageOf(second)->isVisible());

        const int before = f.pageOf(second)->clicks;
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(group->pageRectGlobal().center()));
        QCOMPARE(f.pageOf(second)->clicks, before + 1);
        QCOMPARE(f.manager.model().group(groupId)->activeTab, second);
    }

    // Hovering an inactive regular tab reveals the close button at its right end,
    // which closes it without selecting it; middle-clicking closes as well.
    void closeButtonAndMiddleClickCloseWithoutSelecting()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow();
        const auto keep = f.addTab(window, QStringLiteral("Keep"));
        const auto byButton = f.addTab(window, QStringLiteral("Close button"));
        const auto byMiddle = f.addTab(window, QStringLiteral("Middle click"));
        QVERIFY(f.manager.activateTab(keep));
        const auto groupId = f.manager.model().groupForTab(keep);

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(groupId)));
        QQuickItem* targetItem = nullptr;
        QTRY_VERIFY((targetItem = settledTab(view, group, byButton)));

        QVector<TabId> activated;
        connect(&f.manager, &WindowManager::layoutChanged, this, [&] {
            if (const auto* g = f.manager.model().group(groupId)) activated.append(g->activeTab);
        });

        QTest::mouseMove(view, view->mapFromGlobal(test::tabPoint(group, byButton)));
        QQuickItem* closeButton = nullptr;
        QTRY_VERIFY((closeButton = tabActionButton(targetItem)));
        QVERIFY(closeButton->mapToItem(targetItem, QPointF(closeButton->width() / 2, 0)).x() > targetItem->width() / 2);

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(closeButton));
        QTRY_VERIFY(!f.manager.model().tab(byButton));
        QVERIFY(!activated.contains(byButton));
        QCOMPARE(f.manager.context(window).tab, keep);

        QTRY_VERIFY(settledTab(view, group, byMiddle));
        QTest::mouseClick(view, Qt::MiddleButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, byMiddle)));
        QTRY_VERIFY(!f.manager.model().tab(byMiddle));
        QVERIFY(f.manager.model().tab(keep));
        QCOMPARE(f.manager.context(window).tab, keep);
    }

    void stickyCloseProtectionFollowsTheSetting_data()
    {
        QTest::addColumn<StickyTabCloseGuard>("guard");
        QTest::newRow("keyboard-and-mouse") << StickyTabCloseGuard::KeyboardAndMouse;
        QTest::newRow("keyboard") << StickyTabCloseGuard::Keyboard;
        QTest::newRow("mouse") << StickyTabCloseGuard::Mouse;
        QTest::newRow("never") << StickyTabCloseGuard::Never;
    }

    void stickyCloseProtectionFollowsTheSetting()
    {
        QFETCH(StickyTabCloseGuard, guard);
        const bool blockKeys = guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Keyboard;
        const bool blockMouse = guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Mouse;

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.preventStickyClose = guard;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({900, 420});
        QVector<TabId> ids;
        for (int index = 0; index < 5; ++index) ids.append(f.addTab(window, QStringLiteral("Tab %1").arg(index)));
        for (const int index : {0, 1, 2}) QVERIFY(f.manager.setTabSticky(ids[index], true));
        const auto groupId = f.manager.model().groupForTab(ids[0]);

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);

        // Compact single-row sticky tabs have no close button even on hover.
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(groupId)));
        QQuickItem* stickyItem = nullptr;
        QTRY_VERIFY((stickyItem = settledTab(view, group, ids[0])));
        QTest::mouseMove(view, view->mapFromGlobal(test::tabPoint(group, ids[0])));
        QVERIFY(!tabActionButton(stickyItem));

        const auto sendCloseKey = [&](int index, Qt::KeyboardModifiers modifiers) {
            QVERIFY(f.manager.focusPane(ids[index], f.manager.model().tab(ids[index])->activePane));
            QTest::keyClick(view, Qt::Key_W, modifiers);
        };

        sendCloseKey(0, Qt::ControlModifier);
        QCOMPARE(bool(f.manager.model().tab(ids[0])), blockKeys);
        if (blockKeys) QCOMPARE(f.manager.model().group(groupId)->activeTab, ids[3]);

        sendCloseKey(1, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(bool(f.manager.model().tab(ids[1])), blockKeys);

        QTRY_VERIFY(settledTab(view, group, ids[2]));
        QTest::mouseClick(view, Qt::MiddleButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, ids[2])));
        QTRY_COMPARE(bool(f.manager.model().tab(ids[2])), blockMouse);

        sendCloseKey(3, Qt::ControlModifier);
        QVERIFY(!f.manager.model().tab(ids[3]));

        // Explicit close commands close sticky tabs regardless of the guard.
        for (const auto tab : {ids[0], ids[1], ids[2]}) {
            if (!f.manager.model().tab(tab)) continue;
            auto context = f.manager.context(window);
            context.group = groupId;
            context.tab = tab;
            context.pane = f.manager.model().tab(tab)->activePane;
            QVERIFY(f.manager.executeInContext(QStringLiteral("workspace.closeTab"), context));
            QVERIFY(!f.manager.model().tab(tab));
        }
    }

    // When a protected sticky tab's own group has no regular tab, the close
    // shortcut falls back to another group's regular tab, or changes nothing
    // when every tab is sticky.
    void blockedCloseShortcutFallsBackAcrossGroups()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow({900, 420});
        const auto sticky = f.addTab(window, QStringLiteral("Sticky"));
        const auto other = f.addTab(window, QStringLiteral("Other"));
        QVERIFY(f.manager.setTabSticky(sticky, true));
        QVERIFY(f.manager.moveTab(other, f.manager.model().groupForTab(sticky), Placement::Right));

        auto* view = f.activateView(window);
        QVERIFY(view);
        QVERIFY(f.manager.focusPane(sticky, f.manager.model().tab(sticky)->activePane));
        QCOMPARE(f.manager.context(window).tab, sticky);

        QTest::keyClick(view, Qt::Key_W, Qt::ControlModifier);
        QVERIFY(f.manager.model().tab(sticky));
        QCOMPARE(f.manager.context(window).tab, other);

        QVERIFY(f.manager.setTabSticky(other, true));
        QVERIFY(f.manager.focusPane(sticky, f.manager.model().tab(sticky)->activePane));
        QTest::keyClick(view, Qt::Key_W, Qt::ControlModifier);
        QVERIFY(f.manager.model().tab(sticky));
        QVERIFY(f.manager.model().tab(other));
        QCOMPARE(f.manager.context(window).tab, sticky);
    }

    // A non-compact sticky tab's pin button unsticks it without closing it;
    // a pinned sidebar group's buttons unpin its active tab or the whole edge.
    void unpinActionsUnstickTabsAndPinnedGroups()
    {
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.stickyTabsOnSeparateRow = true;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({920, 480});
        const auto sticky = f.addTab(window, QStringLiteral("Pinned tab"));
        const auto regular = f.addTab(window, QStringLiteral("Regular tab"));
        QVERIFY(f.manager.setTabSticky(sticky, true));
        QVERIFY(f.manager.activateTab(regular));
        const auto centralGroup = f.manager.model().groupForTab(sticky);

        const auto sideA = f.addTab(window, QStringLiteral("Sidebar A"));
        const auto sideB = f.addTab(window, QStringLiteral("Sidebar B"));
        const auto sideC = f.addTab(window, QStringLiteral("Sidebar C"));
        QVERIFY(f.manager.moveTabToEdge(sideA, Edge::Left, true));
        const auto sideGroup = f.manager.model().groupForTab(sideA);
        QVERIFY(f.manager.moveTab(sideB, sideGroup));
        QVERIFY(f.manager.moveTab(sideC, sideGroup));
        QVERIFY(f.manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", sideGroup}, {"extent", 360}}, window));
        QVERIFY(f.manager.activateTab(sideA));
        QVERIFY(f.manager.activateTab(regular));

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* central = nullptr;
        QTRY_VERIFY((central = surface->group(centralGroup)));
        QQuickItem* stickyItem = nullptr;
        QTRY_VERIFY((stickyItem = settledTab(view, central, sticky)) && settledTab(view, central, regular));
        // On its own row the sticky tab sits above the regular one.
        QVERIFY(test::tabPoint(central, sticky).y() < test::tabPoint(central, regular).y());

        QTest::mouseMove(view, view->mapFromGlobal(test::tabPoint(central, sticky)));
        QQuickItem* unpinTab = nullptr;
        QTRY_VERIFY((unpinTab = tabActionButton(stickyItem)));
        QCOMPARE(QAccessible::queryAccessibleInterface(unpinTab)->text(QAccessible::Name), QStringLiteral("Unpin"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(unpinTab));
        QTRY_VERIFY(!f.manager.isTabSticky(sticky));
        QVERIFY(f.manager.model().tab(sticky));

        GroupItem* side = nullptr;
        QTRY_VERIFY((side = surface->group(sideGroup)));
        QQuickItem* unpinCurrent = nullptr;
        QTRY_VERIFY((unpinCurrent = groupAskButton(view, side, GroupItem::UnpinCurrent)));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(unpinCurrent));
        QTRY_COMPARE(f.manager.model().autoHiddenTabs(window, Edge::Left), QVector<TabId>{sideA});

        QQuickItem* unpinAll = nullptr;
        QTRY_VERIFY((unpinAll = groupAskButton(view, side, GroupItem::UnpinAll)));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(unpinAll));
        QTRY_COMPARE(f.manager.model().autoHiddenTabs(window, Edge::Left).size(), 3);
        QVERIFY(!f.manager.model().pinnedLayout(window, Edge::Left));
    }

    // Left-clicking "+" runs the default creation command in that group;
    // right-clicking or holding "+" opens the type menu.
    void newTabButtonCreatesDefaultAndOpensTypeMenu()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow();
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto second = f.addTab(window, QStringLiteral("Second"));
        QVERIFY(f.manager.moveTab(second, f.manager.model().groupForTab(first), Placement::Right));
        const auto targetGroup = f.manager.model().groupForTab(second);

        QVector<QPair<QString, GroupId>> runs;
        for (const auto* id : {"test.default", "test.alternate"}) {
            Command command;
            command.id = QString::fromLatin1(id);
            command.title = QString::fromLatin1(id);
            command.execute = [&, name = command.id](const CommandContext& context) {
                runs.append({name, context.group});
                return !f.addTab(context.window, name, context.group).isNull();
            };
            QVERIFY(f.manager.commands().add(std::move(command)));
        }
        QVERIFY(f.manager.setTabCreationCommands(QStringLiteral("test.default"),
                                                  {QStringLiteral("test.default"), QStringLiteral("test.alternate")}));
        QVERIFY(f.manager.activateTab(first));

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(targetGroup)));
        QQuickItem* plus = nullptr;
        QTRY_VERIFY((plus = groupControl(view, group, QStringLiteral("NewTabButton"))) && plus->isVisible());

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(plus));
        QTRY_COMPARE(runs.size(), 1);
        QCOMPARE(runs.first(), (QPair<QString, GroupId>{QStringLiteral("test.default"), targetGroup}));

        // The menu comes out of the button, in the window; its rows can be
        // clicked once they are in place.
        const auto kind = [&](const char* name) { return namedItem(view->contentItem(), QString::fromLatin1(name)); };
        const auto inPlace = [&](const char* name) {
            const auto* row = kind(name);
            return row && row->isEnabled() && qFuzzyCompare(row->mapToScene({100, 0}).x() - row->mapToScene({0, 0}).x(), 100);
        };
        QVERIFY(!kind("test.default"));

        // Right-clicking "+" opens the type list as a normal context menu at the pointer.
        QTRY_VERIFY((plus = groupControl(view, group, QStringLiteral("NewTabButton"))) && plus->isVisible());
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, sceneCenter(plus));
        QTRY_VERIFY(popup(view));
        auto* contextMenu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(contextMenu));
        QTRY_VERIFY(namedItem(contextMenu->contentItem(), QStringLiteral("test.default")));
        QVERIFY(namedItem(contextMenu->contentItem(), QStringLiteral("test.alternate")));
        QTest::keyClick(contextMenu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));

        // Holding "+" opens the same menu and executes the chosen type in that group.
        QTRY_VERIFY((plus = groupControl(view, group, QStringLiteral("NewTabButton"))) && plus->isVisible());
        const QPoint holdAt = sceneCenter(plus);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, holdAt);
        QTRY_VERIFY(kind("test.alternate"));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, holdAt);
        QTRY_VERIFY(inPlace("test.alternate"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(kind("test.alternate")));
        QTRY_COMPARE(runs.size(), 2);
        QCOMPARE(runs.last(), (QPair<QString, GroupId>{QStringLiteral("test.alternate"), targetGroup}));
        QTRY_VERIFY(!kind("test.default"));
    }

    // Clicking a folder's head collapses and expands its tabs (keeping the
    // active one in sight when inside the folder); in a vertical bar the
    // folder's hover "+" creates a tab directly inside that folder.
    void folderHeaderFoldsAndCreatesTabsInFolder_data()
    {
        QTest::addColumn<bool>("vertical");
        QTest::newRow("horizontal") << false;
        QTest::newRow("vertical") << true;
    }

    void folderHeaderFoldsAndCreatesTabsInFolder()
    {
        QFETCH(bool, vertical);
        WorkspaceFixture f;
        if (vertical) {
            auto appearance = f.manager.tabAppearance();
            appearance.centralPlacement = TabBarPlacement::Left;
            QVERIFY(f.manager.setTabAppearance(appearance));
        }
        Command create;
        create.id = QStringLiteral("test.new");
        create.title = QStringLiteral("New");
        create.execute = [&](const CommandContext& ctx) { return !f.addTab(ctx.window, QStringLiteral("Added"), ctx.group).isNull(); };
        QVERIFY(f.manager.commands().add(std::move(create)));
        QVERIFY(f.manager.setTabCreationCommands(QStringLiteral("test.new"), {QStringLiteral("test.new")}));

        const auto window = f.openWindow({900, 480});
        const auto outside = f.addTab(window, QStringLiteral("Outside"));
        const auto memberA = f.addTab(window, QStringLiteral("Member A"));
        const auto memberB = f.addTab(window, QStringLiteral("Member B"));
        const auto folder = f.manager.createTabFolder({memberA, memberB}, QStringLiteral("Work"));
        QVERIFY(!folder.isNull());
        QVERIFY(f.manager.activateTab(outside));
        const auto groupId = f.manager.model().groupForTab(outside);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, folder) && settledTab(view, group, memberA) && settledTab(view, group, memberB));

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, folder)));
        QTRY_VERIFY(f.manager.model().folder(folder)->collapsed);
        QTRY_COMPARE(group->tabs()->number(memberA), 0);
        QCOMPARE(group->tabs()->number(memberB), 0);

        // Activating a tab inside a collapsed folder shows that tab alone under the head.
        QVERIFY(f.manager.activateTab(memberB));
        QTRY_VERIFY(settledTab(view, group, memberB));
        QCOMPARE(group->tabs()->number(memberA), 0);

        QTRY_VERIFY(settledTab(view, group, folder));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, folder)));
        QTRY_VERIFY(!f.manager.model().folder(folder)->collapsed);
        QTRY_VERIFY(settledTab(view, group, memberA) && settledTab(view, group, memberB));

        if (vertical) {
            auto* headItem = settledTab(view, group, folder);
            QVERIFY(headItem);
            QTest::mouseMove(view, view->mapFromGlobal(test::tabPoint(group, folder)));
            QQuickItem* addInFolder = nullptr;
            QTRY_VERIFY((addInFolder = tabActionButton(headItem)) && addInFolder->opacity() == 1.0);
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(addInFolder));
            QTRY_COMPARE(f.manager.model().folderTabs(folder).size(), 3);
        }
    }

    // Right-clicking a folder head, an inactive tab, or empty space in the bar
    // opens the folder, tab, or group menu respectively without changing selection.
    void contextMenusTargetFolderTabAndEmptyBar_data()
    {
        QTest::addColumn<bool>("vertical");
        QTest::newRow("horizontal-rows") << false;
        QTest::newRow("vertical-column") << true;
    }

    void contextMenusTargetFolderTabAndEmptyBar()
    {
        QFETCH(bool, vertical);
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        if (vertical) appearance.centralPlacement = TabBarPlacement::Left;
        else {
            appearance.multiline = true;
            appearance.minimumTabWidth = 120;
        }
        QVERIFY(f.manager.setTabAppearance(appearance));

        // Five items (active, inactive, folder head + 2 members) leave the
        // bottom-right of a 2-to-4-column grid and of a vertical column free.
        const auto window = f.openWindow({760, 500});
        const auto active = f.addTab(window, QStringLiteral("Active"));
        const auto inactive = f.addTab(window, QStringLiteral("Inactive"));
        const auto memberA = f.addTab(window, QStringLiteral("Folder A"));
        const auto memberB = f.addTab(window, QStringLiteral("Folder B"));
        const auto folder = f.manager.createTabFolder({memberA, memberB}, QStringLiteral("Work"));
        QVERIFY(!folder.isNull());
        QVERIFY(f.manager.activateTab(active));
        const auto groupId = f.manager.model().groupForTab(active);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, folder) && settledTab(view, group, inactive));

        // 1. Folder head context menu.
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, folder)));
        QTRY_VERIFY(popup(view));
        QVERIFY(QTest::qWaitForWindowExposed(popup(view)));
        QVERIFY(namedItem(popup(view)->contentItem(), QStringLiteral("tabFolder.toggleCollapsed")));
        QVERIFY(!namedItem(popup(view)->contentItem(), QStringLiteral("workspace.closeTab")));
        QCOMPARE(f.manager.model().group(groupId)->activeTab, active);
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));

        // 2. Empty bar space context menu.
        auto* bar = tabBarOf(view, group);
        QVERIFY(bar && bar->width() > 30 && bar->height() > 30);
        const QPoint emptyScene = bar->mapToScene(QPointF(bar->width() - 12, bar->height() - 12)).toPoint();
        for (const QUuid item : {active, inactive, folder, memberA, memberB}) {
            auto* tab = test::tabItem(group, item);
            QVERIFY(!tab || !tab->mapRectToScene(tab->boundingRect()).contains(QPointF(emptyScene)));
        }
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, emptyScene);
        QTRY_VERIFY(popup(view));
        QVERIFY(QTest::qWaitForWindowExposed(popup(view)));
        QVERIFY(namedItem(popup(view)->contentItem(), QStringLiteral("group.close")));
        QVERIFY(!namedItem(popup(view)->contentItem(), QStringLiteral("workspace.closeTab")));
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));

        // 3. Inactive tab context menu acts on that tab without activating it.
        QTRY_VERIFY(settledTab(view, group, inactive));
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, inactive)));
        QTRY_VERIFY(popup(view));
        auto* tabMenu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(tabMenu));
        QCOMPARE(f.manager.model().group(groupId)->activeTab, active);
        auto* closeRow = namedItem(tabMenu->contentItem(), QStringLiteral("workspace.closeTab"));
        QVERIFY(closeRow);
        QTest::mouseClick(tabMenu, Qt::LeftButton, Qt::NoModifier, sceneCenter(closeRow));
        QTRY_VERIFY(!f.manager.model().tab(inactive));
        QCOMPARE(f.manager.model().group(groupId)->activeTab, active);
        QTRY_VERIFY(!popup(view));
    }

    // Menu and Shift+F10 on a focused TabBar open the active tab's menu.
    void keyboardMenuKeyOpensActiveTabMenu_data()
    {
        QTest::addColumn<Qt::Key>("key");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("menu-key") << Qt::Key_Menu << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("shift-f10") << Qt::Key_F10 << Qt::KeyboardModifiers(Qt::ShiftModifier);
    }

    void keyboardMenuKeyOpensActiveTabMenu()
    {
        QFETCH(Qt::Key, key);
        QFETCH(Qt::KeyboardModifiers, modifiers);

        WorkspaceFixture f;
        const auto window = f.openWindow({500, 340});
        QVector<TabId> tabs;
        for (int i = 0; i < 6; ++i) tabs.append(f.addTab(window, QStringLiteral("Workspace %1").arg(i)));
        QVERIFY(f.manager.activateTab(tabs[0]));
        const auto groupId = f.manager.model().groupForTab(tabs[0]);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, tabs[0]));

        // Scroll away first so the active tab is not at its unscrolled spot.
        sendWheel(view, view->mapFromGlobal(group->barRectGlobal().center()), -240);
        auto* bar = tabBarOf(view, group);
        QVERIFY(bar);
        bar->forceActiveFocus();
        QTRY_VERIFY(bar->hasActiveFocus());

        QTest::keyClick(view, key, modifiers);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* closeRow = namedItem(menu->contentItem(), QStringLiteral("workspace.closeTab"));
        QVERIFY(closeRow);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, sceneCenter(closeRow));
        QTRY_VERIFY(!f.manager.model().tab(tabs[0]));
        QVERIFY(f.manager.model().tab(tabs[1]));
    }

    // In a single-row bar the tab-list button appears once the tabs no longer
    // fit, and opens the full tab list of that group.
    void overflowShowsTabListButton()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow({760, 380});
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto second = f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(first);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, first) && settledTab(view, group, second));

        auto* listButton = groupControl(view, group, QStringLiteral("TabListButton"));
        QVERIFY(!listButton || !listButton->isVisible());

        QVector<TabId> all{first, second};
        for (int i = 2; i < 12; ++i) all.append(f.addTab(window, QStringLiteral("Session %1").arg(i)));
        QTRY_VERIFY((listButton = groupControl(view, group, QStringLiteral("TabListButton"))) && listButton->isVisible());

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(listButton));
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        for (const auto id : all)
            QVERIFY(namedItem(menu->contentItem(), id.toString(QUuid::WithoutBraces)));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
    }

    // Collapsed multiline bars show one row and the expand button; expanding
    // either pushes the content down or overlays it until dismissed.
    void collapsedMultilineRowsExpandAndCollapse_data()
    {
        QTest::addColumn<TabRowExpansion>("expansion");
        QTest::newRow("push") << TabRowExpansion::Push;
        QTest::newRow("overlay") << TabRowExpansion::Overlay;
    }

    void collapsedMultilineRowsExpandAndCollapse()
    {
        QFETCH(TabRowExpansion, expansion);

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.multiline = true;
        appearance.showAllRows = false;
        appearance.rowExpansion = expansion;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({1000, 440});
        QVector<TabId> tabs;
        for (int i = 0; i < 12; ++i) tabs.append(f.addTab(window, QStringLiteral("Row tab %1").arg(i)));
        const auto groupId = f.manager.model().groupForTab(tabs[0]);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QQuickItem* rowsButton = nullptr;
        QTRY_VERIFY((rowsButton = groupControl(view, group, QStringLiteral("TabRowsButton"))) && rowsButton->isVisible());

        const QRect singleBar = group->barRectGlobal();
        const QRect initialPage = group->pageRectGlobal();
        QVERIFY(!singleBar.isEmpty() && !initialPage.isEmpty());
        // The row with the current tab, whichever that is.
        const auto* strip = groupControl(view, group, QStringLiteral("TabStrip"));
        for (const int at : {0, 11}) {
            QVERIFY(f.manager.activateTab(tabs[at]));
            QTRY_VERIFY(settledTab(view, group, tabs[at]));
            QTRY_VERIFY(singleBar.contains(test::tabPoint(group, tabs[at])));
        }

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(rowsButton));
        QTRY_VERIFY(group->barRectGlobal().height() > singleBar.height() + 10);

        if (expansion == TabRowExpansion::Push) {
            QTRY_VERIFY(group->pageRectGlobal().top() > initialPage.top());
            QTRY_VERIFY(settledTab(view, group, tabs[1]));
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, tabs[1])));
            QTRY_COMPARE(f.manager.model().group(groupId)->activeTab, tabs[1]);
            QVERIFY(group->barRectGlobal().height() > singleBar.height() + 10);

            QTRY_VERIFY((rowsButton = groupControl(view, group, QStringLiteral("TabRowsButton"))) && rowsButton->isVisible());
            // The page comes back with the rows, not before them.
            auto* look = qmlEngine(rowsButton)->singletonInstance<QObject*>("GlassUi", "GlassTheme");
            const auto still = look->property("reduceMotion");
            look->setProperty("reduceMotion", false);
            const auto restore = qScopeGuard([&] { look->setProperty("reduceMotion", still); });
            auto* bar = tabBarOf(view, group);
            int pictures = 0, together = 0;
            const auto watch = connect(bar, &QQuickItem::implicitHeightChanged, bar, [&] {
                ++pictures;
                together += strip->property("takenHeight").toDouble() == bar->implicitHeight();
            });
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(rowsButton));
            QTRY_COMPARE(group->barRectGlobal().height(), singleBar.height());
            disconnect(watch);
            QVERIFY(pictures > 1);
            QCOMPARE(together, pictures);
        } else {
            QCOMPARE(group->pageRectGlobal(), initialPage);
            QVERIFY(group->barRectGlobal().intersects(group->pageRectGlobal()));
            const QPoint uncovered(initialPage.center().x(), initialPage.bottom() - 12);
            QVERIFY(!group->barRectGlobal().contains(uncovered));
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(uncovered));
            QTRY_COMPARE(group->barRectGlobal().height(), singleBar.height());

            // They also come out under a pointer that rests on the button, and
            // go with it unless that is clicked.
            const auto rest = [&] {
                QTest::mouseMove(view, sceneCenter(rowsButton));
                QTRY_VERIFY(group->barRectGlobal().height() > singleBar.height() + 10);
            };
            rest();
            QTest::mouseMove(view, view->mapFromGlobal(uncovered));
            QTRY_COMPARE(group->barRectGlobal().height(), singleBar.height());
            rest();
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(rowsButton));
            QVERIFY(!strip->property("passing").toBool()); // Nothing closes them when the pointer leaves.
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(rowsButton));
        }

        QTRY_COMPARE(group->barRectGlobal().height(), singleBar.height());
        QTRY_COMPARE(group->pageRectGlobal(), initialPage);
    }

    // With wheelExpandRows enabled, turning the wheel towards the page expands
    // collapsed rows and turning it away collapses them again.
    void wheelExpandsAndCollapsesRows()
    {
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.multiline = true;
        appearance.showAllRows = false;
        appearance.rowExpansion = TabRowExpansion::Push;
        appearance.wheelExpandRows = true;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({1000, 440});
        QVector<TabId> tabs;
        for (int i = 0; i < 10; ++i) tabs.append(f.addTab(window, QStringLiteral("Wheel tab %1").arg(i)));
        const auto groupId = f.manager.model().groupForTab(tabs[0]);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, tabs.last()));

        const int singleHeight = group->barRectGlobal().height();
        const QPoint overBar = view->mapFromGlobal(group->barRectGlobal().center());
        QTest::mouseMove(view, overBar);
        sendWheel(view, overBar, -120);
        QTRY_VERIFY(group->barRectGlobal().height() > singleHeight + 10);

        // Adding another tab while hovered keeps the rows open.
        tabs.append(f.addTab(window, QStringLiteral("Extra"), groupId));
        QTRY_VERIFY(settledTab(view, group, tabs.last()));
        QVERIFY(group->barRectGlobal().height() > singleHeight + 10);

        sendWheel(view, view->mapFromGlobal(group->barRectGlobal().center()), 120);
        QTRY_COMPARE(group->barRectGlobal().height(), singleHeight);

        appearance.wheelExpandRows = false;
        QVERIFY(f.manager.setTabAppearance(appearance));
        QTRY_VERIFY(!group->look().wheelOpens);
        sendWheel(view, view->mapFromGlobal(group->barRectGlobal().center()), -120);
        QVERIFY(!groupControl(view, group, QStringLiteral("TabStrip"))->property("open").toBool());
    }

    // The bar of a lone group lies among the strips; splitting into two groups
    // returns each bar to its own pane, and merging puts it back.
    void theOnlyBarLiesAmongTheStrips()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow({900, 480});
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto second = f.addTab(window, QStringLiteral("Second"));
        const auto firstGroup = f.manager.model().groupForTab(first);

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* firstItem = nullptr;
        QTRY_VERIFY((firstItem = surface->group(firstGroup)));
        QTRY_VERIFY(settledTab(view, firstItem, first));

        QVERIFY(surface->titleTaken());
        QVERIFY(firstItem->titlePlace() != nullptr);
        QVERIFY(firstItem->barRectGlobal().bottom() <= surface->globalRect().top());

        // Splitting gives each group its own bar inside its own pane.
        QVERIFY(f.manager.moveTab(second, firstGroup, Placement::Right));
        const auto secondGroup = f.manager.model().groupForTab(second);
        GroupItem* secondItem = nullptr;
        QTRY_VERIFY((secondItem = surface->group(secondGroup)));
        QTRY_VERIFY(!surface->titleTaken());
        QVERIFY(!firstItem->titlePlace());
        QVERIFY(!secondItem->titlePlace());
        QTRY_VERIFY(settledTab(view, firstItem, first) && settledTab(view, secondItem, second));

        const auto rects = surface->groupRects();
        QVERIFY(rects.value(firstGroup).contains(firstItem->barRectGlobal().center()));
        QVERIFY(rects.value(secondGroup).contains(secondItem->barRectGlobal().center()));

        // Closing the second group puts the remaining bar back in the title bar.
        QVERIFY(f.manager.closeTab(second));
        QTRY_VERIFY(surface->titleTaken());
        QVERIFY(firstItem->titlePlace() != nullptr);

        // Without room beside the menus the bar goes back to its pane.
        view->resize(420, 480);
        QTRY_VERIFY(!surface->titleTaken());
        QTRY_VERIFY(settledTab(view, firstItem, first));
        QVERIFY(surface->groupRects().value(firstGroup).contains(firstItem->barRectGlobal().center()));
        view->resize(900, 480);
        QTRY_VERIFY(surface->titleTaken());

        // With its place at the bottom, it is among the strips there.
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = TabBarPlacement::Bottom;
        QVERIFY(f.manager.setTabAppearance(appearance));
        QTRY_VERIFY(surface->titleTaken() && firstItem->barRectGlobal().top() >= surface->globalRect().bottom());
        QTRY_VERIFY(settledTab(view, firstItem, first));

        // The setting keeps it with the content.
        appearance.joinToolbars = false;
        QVERIFY(f.manager.setTabAppearance(appearance));
        QTRY_VERIFY(!surface->titleTaken());
        QVERIFY(!firstItem->titlePlace());
        QTRY_VERIFY(surface->groupRects().value(firstGroup).contains(firstItem->barRectGlobal().center()));
        QVERIFY(firstItem->barRectGlobal().top() >= firstItem->pageRectGlobal().bottom());
    }

    // Hiding tab bars hides every central strip while keeping pinned sidebar
    // strips and live pages; single-tab floating windows hide their strip by
    // default until a second tab joins or the window is promoted.
    void hidingAndSingleTabRulesControlWhichBarsShow_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("workbench") << false;
        QTest::newRow("floating") << true;
    }

    void hidingAndSingleTabRulesControlWhichBarsShow()
    {
        QFETCH(bool, floating);

        WorkspaceFixture f;
        const auto root = f.openWindow();
        const auto target = floating ? f.openWindow({760, 420}, WindowKind::Floating, root) : root;
        const auto first = f.addTab(target, QStringLiteral("First"));

        auto* view = f.activateView(target);
        QVERIFY(view);
        auto* surface = f.dock(target);
        QVERIFY(surface);

        QTRY_COMPARE(int(surface->tabBarRects().size()), floating ? 0 : 1);
        const QPointer<ClickablePage> page = f.pageOf(first);
        QVERIFY(page && page->isVisible());

        const auto second = f.addTab(target, QStringLiteral("Second"));
        QVERIFY(f.manager.moveTab(second, f.manager.model().groupForTab(first), Placement::Right));
        const auto pinned = f.addTab(target, QStringLiteral("Pinned"));
        QVERIFY(f.manager.moveTabToEdge(pinned, Edge::Left, true));
        QTRY_COMPARE(int(surface->tabBarRects().size()), 3);

        QVERIFY(f.manager.execute(QStringLiteral("window.tabBars.toggle"), {}, target));
        QVERIFY(!f.manager.tabBarsVisible(target));
        QTRY_COMPARE(int(surface->tabBarRects().size()), 1);
        auto* pinnedGroup = surface->group(f.manager.model().groupForTab(pinned));
        QVERIFY(pinnedGroup && !pinnedGroup->barRectGlobal().isEmpty());
        QVERIFY(surface->group(f.manager.model().groupForTab(first))->barRectGlobal().isEmpty());
        QCOMPARE(f.pageOf(first), page.data());
        QVERIFY(page->isVisible());

        QVERIFY(f.manager.setTabBarsVisible(target, true));
        QTRY_COMPARE(int(surface->tabBarRects().size()), 3);

        if (floating) {
            QVERIFY(f.manager.closeTab(pinned));
            QVERIFY(f.manager.closeTab(second));
            QTRY_COMPARE(int(surface->tabBarRects().size()), 0);
            QVERIFY(f.manager.promoteWindow(target));
            QTRY_COMPARE(int(surface->tabBarRects().size()), 1);
            QVERIFY(f.manager.demoteWindow(target, root));
            QTRY_COMPARE(int(surface->tabBarRects().size()), 0);
        }
    }

    // A folder made from the menu of a tab is named right away, in its place.
    void newFolderIsNamedInItsPlace_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("line") << TabBarPlacement::Top;
        QTest::newRow("folded column") << TabBarPlacement::Left;
    }

    void newFolderIsNamedInItsPlace()
    {
        QFETCH(TabBarPlacement, placement);
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));
        const auto window = f.openWindow({900, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        const auto other = f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(tab);
        if (placement == TabBarPlacement::Left) QVERIFY(f.manager.setGroupTabStrip(groupId, 0, true));

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, other));
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, other)));
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* row = namedItem(menu->contentItem(), QStringLiteral("tabFolder.new"));
        QVERIFY(row);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, sceneCenter(row));
        QTRY_VERIFY(!popup(view));

        const auto folder = f.manager.model().tab(other)->folder;
        QVERIFY(!folder.isNull());
        auto* bar = tabBarOf(view, group);
        QTRY_VERIFY(bar && view->activeFocusItem() && view->activeFocusItem() != bar && bar->isAncestorOf(view->activeFocusItem()));
        for (const char letter : QByteArrayLiteral("Work")) QTest::keyClick(view, letter);
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(f.manager.model().folder(folder)->name, QStringLiteral("Work"));
        QVERIFY(!bar->isAncestorOf(view->activeFocusItem()));
    }

    // The pointer goes to the button for a new tab in the folded sheet, which
    // unfolds then: the button has to stay under it.
    void newTabButtonStaysUnderThePointer_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("left") << TabBarPlacement::Left;
        QTest::newRow("right") << TabBarPlacement::Right;
    }

    void newTabButtonStaysUnderThePointer()
    {
        QFETCH(TabBarPlacement, placement);
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));
        Command create;
        create.id = QStringLiteral("test.new");
        create.title = QStringLiteral("New");
        create.execute = [&](const CommandContext& ctx) { return !f.addTab(ctx.window, QStringLiteral("Added"), ctx.group).isNull(); };
        QVERIFY(f.manager.commands().add(std::move(create)));
        QVERIFY(f.manager.setTabCreationCommands(QStringLiteral("test.new"), {QStringLiteral("test.new")}));

        const auto window = f.openWindow({900, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        const auto groupId = f.manager.model().groupForTab(tab);
        QVERIFY(f.manager.setGroupTabStrip(groupId, 0, true));
        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QQuickItem* sheet = nullptr;
        QQuickItem* plus = nullptr;
        QTRY_VERIFY((sheet = groupControl(view, group, QStringLiteral("TabSheet")))
                    && sheet->width() == sheet->property("foldedWidth").toDouble()
                    && (plus = groupControl(view, group, QStringLiteral("NewTabButton"))) && plus->isVisible());
        const QPoint at = sceneCenter(plus);
        QTest::mouseMove(view, at);
        QTRY_COMPARE(sheet->width(), sheet->property("fullWidth").toDouble());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, at);
        QTRY_COMPARE(f.manager.model().group(groupId)->tabs.size(), 2);
    }

    // Resizing a vertical tab sheet's inner edge and toggling icon-only mode
    // save into the group's layout record and survive a layout restore.
    void verticalColumnResizeAndFoldPersist_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("left") << TabBarPlacement::Left;
        QTest::newRow("right") << TabBarPlacement::Right;
    }

    void verticalColumnResizeAndFoldPersist()
    {
        QFETCH(TabBarPlacement, placement);
        const bool onRight = placement == TabBarPlacement::Right;

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({940, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(tab);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QQuickItem* sheet = nullptr;
        QTRY_VERIFY((sheet = groupControl(view, group, QStringLiteral("TabSheet"))) && sheet->isVisible());
        const int beforeWidth = int(std::lround(group->look().columnWidth));

        const QPoint edge = sheet->mapToScene(QPointF(onRight ? 0 : sheet->width(), sheet->height() / 2)).toPoint();
        const QPoint delta(onRight ? -50 : 50, 0);
        QTest::mouseMove(view, edge);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, edge);
        QTest::mouseMove(view, edge + delta / 2);
        QTest::mouseMove(view, edge + delta);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, edge + delta);

        const int resized = beforeWidth + 50;
        QTRY_COMPARE(f.manager.model().group(groupId)->tabStripWidth, resized);
        QCOMPARE(int(std::lround(group->look().columnWidth)), resized);
        QVERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);

        QQuickItem* fold = nullptr;
        QTRY_VERIFY((fold = groupControl(view, group, QStringLiteral("FoldTabsButton"))) && fold->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(fold));
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QVERIFY(group->look().folded);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, resized);

        // Moving the pointer onto the page lets the folded sheet settle narrow.
        QTest::mouseMove(view, view->mapFromGlobal(group->pageRectGlobal().center()));
        QTRY_VERIFY(sheet->width() < resized);

        const QJsonObject saved = f.manager.saveLayout();
        WorkspaceFixture restored;
        QVERIFY(restored.manager.setTabAppearance(appearance));
        QVERIFY(restored.manager.restoreLayout(saved));
        auto* restoredView = restored.activateView(window);
        QVERIFY(restoredView);
        GroupItem* restoredGroup = nullptr;
        QTRY_VERIFY(restored.dock(window) && (restoredGroup = restored.dock(window)->group(groupId)));
        QCOMPARE(restored.manager.model().group(groupId)->tabStripWidth, resized);
        QVERIFY(restored.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(int(std::lround(restoredGroup->look().columnWidth)), resized);
        QVERIFY(restoredGroup->look().folded);
    }

    // Selecting a tab whose activation handler closes the window or tears down
    // the workspace finishes without crashing or leaving stray windows.
    void selectingATabMayCloseItsWindow_data()
    {
        QTest::addColumn<bool>("byKeyboard");
        QTest::addColumn<bool>("destroyWorkspace");
        QTest::newRow("click-closes-window") << false << false;
        QTest::newRow("click-destroys-workspace") << false << true;
        QTest::newRow("key-closes-window") << true << false;
        QTest::newRow("key-destroys-workspace") << true << true;
    }

    void selectingATabMayCloseItsWindow()
    {
        QFETCH(bool, byKeyboard);
        QFETCH(bool, destroyWorkspace);

        auto manager = std::make_unique<WindowManager>();
        auto workspace = std::make_unique<QuickWorkspace>(*manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new ClickablePage; });
        const auto window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Closing"), QSize(760, 420)});
        const auto first = manager->addTab(window, {QStringLiteral("First")});
        const auto second = manager->addTab(window, {QStringLiteral("Second")});
        QVERIFY(manager->activateTab(first));
        const auto groupId = manager->model().groupForTab(first);

        QTRY_VERIFY(workspace->window(window));
        QPointer<QQuickWindow> view = workspace->window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        auto* surface = view->contentItem()->findChild<DockSurfaceItem*>();
        QVERIFY(surface);
        QPointer<GroupItem> group = surface->group(groupId);
        QTRY_VERIFY(group && settledTab(view, group, second));

        bool triggered = false;
        connect(manager.get(), &WindowManager::layoutChanged, this, [&] {
            if (triggered || !manager) return;
            const auto* record = manager->model().group(groupId);
            if (!record || record->activeTab != second) return;
            triggered = true;
            if (destroyWorkspace) {
                workspace.reset();
                manager.reset();
            } else {
                manager->requestCloseWindow(window);
            }
        });

        if (byKeyboard) {
            auto* bar = tabBarOf(view, group);
            QVERIFY(bar);
            bar->forceActiveFocus();
            QTRY_VERIFY(bar->hasActiveFocus());
            QTest::keyClick(view, Qt::Key_Right);
        } else {
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, second)));
        }

        QVERIFY(triggered);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (!destroyWorkspace) QVERIFY(manager->model().windows().isEmpty());
        QTRY_VERIFY(!view && !group);
    }

    // Resizing the window (narrower or wider) or splitting the group keeps the
    // active tab visible inside its bar and retains its page.
    void resizingOrSplittingKeepsCurrentTabVisible_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::newRow("shrink-then-widen") << QStringLiteral("resize");
        QTest::newRow("split-command-left") << QStringLiteral("split-command");
        QTest::newRow("split-move-right") << QStringLiteral("split-move");
    }

    void resizingOrSplittingKeepsCurrentTabVisible()
    {
        QFETCH(QString, operation);

        WorkspaceFixture f;
        const auto window = f.openWindow(operation == QLatin1String("resize") ? QSize(960, 460) : QSize(1040, 520));
        QVector<TabId> tabs;
        for (int i = 0; i < 16; ++i) tabs.append(f.addTab(window, QStringLiteral("Workspace tab %1").arg(i)));
        const TabId active = tabs[13];
        QVERIFY(f.manager.activateTab(active));
        const auto groupId = f.manager.model().groupForTab(active);

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(groupId)));
        QTRY_VERIFY(settledTab(view, group, active));
        const QPointer<ClickablePage> page = f.pageOf(active);
        QVERIFY(page);

        const auto activeInBar = [&] {
            auto* item = settledTab(view, group, active);
            if (!item) return false;
            return group->barRectGlobal().adjusted(-1, -1, 1, 1).contains(globalItemRect(item));
        };
        QTRY_VERIFY(activeInBar());

        if (operation == QLatin1String("resize")) {
            view->resize(420, 460);
            QTRY_COMPARE(view->width(), 420);
            QTRY_VERIFY(activeInBar());
            view->resize(1100, 460);
            QTRY_COMPARE(view->width(), 1100);
            QTRY_VERIFY(activeInBar());
        } else if (operation == QLatin1String("split-command")) {
            QVERIFY(f.manager.execute(QStringLiteral("workspace.splitGroup.left"), {}, window));
            QTRY_VERIFY(activeInBar());
        } else {
            QVERIFY(f.manager.moveTab(tabs.last(), groupId, Placement::Right));
            QTRY_VERIFY(activeInBar());
        }

        QCOMPARE(f.manager.model().group(groupId)->activeTab, active);
        QCOMPARE(group->current(), active);
        QCOMPARE(f.pageOf(active), page.data());
        QVERIFY(f.manager.model().validate());
    }

    // TabAppearance settings and group names propagate to GroupItem::look(),
    // TabModel rows and end controls; transferring a page to another GroupItem
    // leaves it visible in the receiver.
    void appearanceSettingsAndPageHandoffFollowTheGroup()
    {
        WorkspaceFixture f;
        f.manager.setContentSymbol(QStringLiteral("test"), QStringLiteral("terminal"));
        const auto window = f.openWindow({860, 420});
        const auto first = f.addTab(window, QStringLiteral("Alpha"));
        f.addTab(window, QStringLiteral("Bravo"));
        const auto groupId = f.manager.model().groupForTab(first);
        QVERIFY(f.manager.renameGroup(groupId, QStringLiteral("Servers")));

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));

        QTRY_COMPARE(group->look().name, QStringLiteral("Servers"));
        auto* label = groupControl(view, group, QStringLiteral("TabGroupName"));
        QVERIFY(label && label->isVisible());
        QCOMPARE(group->tabs()->rows().first().symbol, QStringLiteral("terminal"));
        QCOMPARE(group->tabs()->rows().first().title, QStringLiteral("Alpha"));

        auto appearance = f.manager.tabAppearance();
        appearance.showIcons = false;
        appearance.showNumbers = true;
        appearance.showNewTabButton = false;
        appearance.showGroupNames = false;
        appearance.minimumTabWidth = 180;
        appearance.maximumStickyTabWidth = 260;
        QVERIFY(f.manager.setTabAppearance(appearance));

        QTRY_VERIFY(group->look().plain);
        QCOMPARE(group->tabs()->rows().first().title, QStringLiteral("1  Alpha"));
        QCOMPARE(group->look().leastWidth, 180.0);
        QCOMPARE(group->look().greatestPinnedWidth, 260.0);
        QVERIFY(group->look().name.isEmpty());
        QVERIFY(!label->isVisible());
        auto* plus = groupControl(view, group, QStringLiteral("NewTabButton"));
        QVERIFY(!plus || !plus->isVisible());

        // Handing a page directly to another GroupItem before clearing or
        // destroying the source keeps the page visible in the receiver.
        QQuickItem page;
        auto source = std::make_unique<GroupItem>();
        auto target = std::make_unique<GroupItem>();
        source->setPage(&page);
        QVERIFY(source->isAncestorOf(page.parentItem()));
        target->setPage(&page);
        auto* targetPlace = page.parentItem();
        QVERIFY(target->isAncestorOf(targetPlace));
        source.reset();
        QCOMPARE(page.parentItem(), targetPlace);
        QVERIFY(page.isVisible());
        target.reset();
        QVERIFY(!page.parentItem());
    }

    // Content tells its symbol at any time: it reaches every place that shows
    // one, and the content stays.
    void everyPlaceShowsTheSymbolOfAPane()
    {
        WorkspaceFixture f;
        f.manager.setContentSymbol(QStringLiteral("test"), QStringLiteral("terminal"));
        Command create;
        create.id = QStringLiteral("test.create");
        create.title = QStringLiteral("Ubuntu");
        create.icon = QStringLiteral("os/ubuntu");
        create.execute = [&](const CommandContext& ctx) { return !f.addTab(ctx.window, QStringLiteral("New"), ctx.group).isNull(); };
        QVERIFY(f.manager.commands().add(std::move(create)));
        QVERIFY(f.manager.setTabCreationCommands(QStringLiteral("test.create"), {QStringLiteral("test.create")}));

        const auto window = f.openWindow({620, 380});
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto side = f.addTab(window, QStringLiteral("Side"));
        QVERIFY(f.manager.moveTabToEdge(side, Edge::Left));
        const auto groupId = f.manager.model().groupForTab(first);
        const auto sideGroup = f.manager.model().groupForTab(side);
        const auto firstPane = f.manager.model().tab(first)->activePane;
        const auto sidePane = f.manager.model().tab(side)->activePane;

        auto* view = f.activateView(window);
        QVERIFY(view);
        auto* surface = f.dock(window);
        QVERIFY(surface);
        GroupItem* group = nullptr;
        QTRY_VERIFY((group = surface->group(groupId)) && settledTab(view, group, first));
        const QPointer<ClickablePage> page = f.pageOf(first);
        QVERIFY(page);
        QCOMPARE(group->tabs()->rows().first().symbol, QStringLiteral("terminal"));

        QVERIFY(f.manager.setPaneSymbol(firstPane, QStringLiteral("os/ubuntu")));
        QTRY_COMPARE(group->tabs()->rows().first().symbol, QStringLiteral("os/ubuntu"));
        QCOMPARE(f.pageOf(first), page.data());

        auto* edgeBar = surface->edgeBar(Edge::Left);
        QVERIFY(edgeBar);
        surface->showPeek(sideGroup, side);
        QTRY_VERIFY(surface->peek() && surface->peek()->symbol() == QStringLiteral("terminal"));
        QVERIFY(f.manager.setPaneSymbol(sidePane, QStringLiteral("os/debian")));
        QTRY_COMPARE(edgeBar->tabs()->rows().first().symbol, QStringLiteral("os/debian"));
        QTRY_COMPARE(surface->peek()->symbol(), QStringLiteral("os/debian"));

        // The menu of the "+", also while it is open. The press closes the
        // panel, and the keys still go to the menu, then to the page.
        QQuickItem* plus = nullptr;
        QTRY_VERIFY((plus = groupControl(view, group, QStringLiteral("NewTabButton"))) && plus->isVisible());
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, sceneCenter(plus));
        QTRY_VERIFY(group->busy() && !group->kinds().isEmpty());
        QCOMPARE(group->kinds().first().toMap().value(QStringLiteral("icon")).toString(), QStringLiteral("os/ubuntu"));
        QVERIFY(f.manager.commands().setIcon(QStringLiteral("test.create"), QStringLiteral("rocket")));
        QTRY_COMPARE(group->kinds().first().toMap().value(QStringLiteral("icon")).toString(), QStringLiteral("rocket"));
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!group->busy());
        QTRY_VERIFY(page->hasActiveFocus());
    }

    // In fullscreen, Escape collapses expanded multiline tab rows before
    // exiting fullscreen.
    void escapeCollapsesExpandedTabRowsBeforeExitingFullscreen()
    {
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.joinToolbars = false;
        appearance.multiline = true;
        appearance.showAllRows = false;
        appearance.rowExpansion = TabRowExpansion::Overlay;
        appearance.minimumTabWidth = 400;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({700, 420});
        TabId first;
        for (int index = 0; index < 12; ++index) {
            const auto tab = f.addTab(window, QStringLiteral("Tab %1").arg(index));
            if (index == 0) first = tab;
        }
        const auto groupId = f.manager.model().groupForTab(first);
        auto* view = f.activateView(window);
        QVERIFY(view);
        QVERIFY(f.manager.setViewMode(window, ViewMode::WindowFullscreen));
        QTRY_COMPARE(f.manager.viewMode(window), ViewMode::WindowFullscreen);

        GroupItem* group = nullptr;
        QQuickItem* strip = nullptr;
        QQuickItem* rowsButton = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (strip = groupControl(view, group, QStringLiteral("TabStrip")))
                    && (rowsButton = groupControl(view, group, QStringLiteral("TabRowsButton")))
                    && rowsButton->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(rowsButton));
        QTRY_VERIFY(strip->property("open").toBool());

        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!strip->property("open").toBool());
        QCOMPARE(f.manager.viewMode(window), ViewMode::WindowFullscreen);

        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(f.manager.viewMode(window), ViewMode::Normal);
    }

    // Folding and unfolding a vertical tab bar only changes tabStripIconsOnly;
    // groups using the default width keep tabStripWidth == 0 and keep following
    // tabs.verticalTabWidth.
    void foldingVerticalColumnKeepsDefaultWidth()
    {
        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = TabBarPlacement::Left;
        appearance.verticalTabWidth = 240;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({940, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(tab);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QQuickItem* fold = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (fold = groupControl(view, group, QStringLiteral("FoldTabsButton"))) && fold->isVisible());
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 0);

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(fold));
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 0);

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(fold));
        QTRY_VERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 0);

        appearance.verticalTabWidth = 300;
        QVERIFY(f.manager.setTabAppearance(appearance));
        QTRY_COMPARE(int(std::lround(group->look().columnWidth)), 300);
    }

    // Pressing Delete on a focused tab bar follows tabs.preventStickyClose just
    // like Ctrl+W.
    void tabBarDeleteRespectsStickyCloseProtection_data()
    {
        QTest::addColumn<StickyTabCloseGuard>("guard");
        QTest::newRow("keyboard-and-mouse") << StickyTabCloseGuard::KeyboardAndMouse;
        QTest::newRow("keyboard") << StickyTabCloseGuard::Keyboard;
        QTest::newRow("mouse") << StickyTabCloseGuard::Mouse;
        QTest::newRow("never") << StickyTabCloseGuard::Never;
    }

    void tabBarDeleteRespectsStickyCloseProtection()
    {
        QFETCH(StickyTabCloseGuard, guard);
        const bool blockKeys = guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Keyboard;

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.preventStickyClose = guard;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({800, 420});
        const auto sticky = f.addTab(window, QStringLiteral("Sticky"));
        const auto regular = f.addTab(window, QStringLiteral("Regular"));
        QVERIFY(f.manager.setTabSticky(sticky, true));
        QVERIFY(f.manager.activateTab(sticky));
        const auto groupId = f.manager.model().groupForTab(sticky);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QQuickItem* bar = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (bar = tabBarOf(view, group)) && settledTab(view, group, sticky));
        bar->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(bar->hasActiveFocus());

        QTest::keyClick(view, Qt::Key_Delete);
        if (blockKeys) {
            QTRY_COMPARE(f.manager.model().group(groupId)->activeTab, regular);
            QVERIFY(f.manager.model().tab(sticky));
        } else {
            QTRY_VERIFY(!f.manager.model().tab(sticky));
        }
    }

    // Prevents an elided group name in TabStrip from having no full-text tooltip.
    void truncatedGroupNameShowsToolTip()
    {
        WorkspaceFixture f;
        const auto window = f.openWindow({600, 400});
        const auto first = f.addTab(window, QStringLiteral("Alpha"));
        const auto groupId = f.manager.model().groupForTab(first);
        const QString longName = QStringLiteral("A very long production cluster group name that cannot fit in the strip");
        QVERIFY(f.manager.renameGroup(groupId, longName));

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId)));
        QQuickItem* label = nullptr;
        QTRY_VERIFY((label = groupControl(view, group, QStringLiteral("TabGroupName"))) && label->isVisible());
        QTRY_VERIFY(label->property("truncated").toBool());

        QObject* tip = nullptr;
        for (auto* child : label->findChildren<QObject*>())
            if (child->inherits("QQuickToolTip")) tip = child;
        QVERIFY(tip);
        tip->setProperty("delay", 0);
        const QPoint at = label->mapToScene(label->boundingRect().center()).toPoint();
        QTest::mouseMove(view, at - QPoint(4, 0));
        QTest::mouseMove(view, at);
        QTRY_VERIFY(tip->property("opened").toBool());
        QCOMPARE(tip->property("text").toString(), longName);
    }

    // Dragging a vertical tab strip inward stops in the safety zone at the
    // narrowest width, folds past the threshold without overwriting the
    // remembered width (including 0 for the default), and dragging outward from
    // icon-only unfolds it again.
    void verticalColumnDragSafetyZoneAndFoldOut_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("left") << TabBarPlacement::Left;
        QTest::newRow("right") << TabBarPlacement::Right;
    }

    void verticalColumnDragSafetyZoneAndFoldOut()
    {
        QFETCH(TabBarPlacement, placement);
        const bool onRight = placement == TabBarPlacement::Right;
        const int sign = onRight ? -1 : 1;

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({940, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(tab);

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QQuickItem* sheet = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (sheet = groupControl(view, group, QStringLiteral("TabSheet"))) && sheet->isVisible());
        const double wide = sheet->property("fullWidth").toDouble();
        const double least = sheet->property("leastWidth").toDouble();
        const double foldedW = sheet->property("foldedWidth").toDouble();
        const double threshold = sheet->property("foldThreshold").toDouble();
        const auto edgePos = [&] {
            return sheet->mapToScene(QPointF(onRight ? 0 : sheet->width(), sheet->height() / 2)).toPoint();
        };

        // Dragging past the threshold from default width (0) folds while preserving tabStripWidth == 0.
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 0);
        const QPoint start = edgePos();
        const QPoint pastFold(start.x() + int(std::lround((threshold - 15 - wide) * sign)), start.y());
        QTest::mouseMove(view, start);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(view, pastFold);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, pastFold);
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 0);
        QTest::mouseMove(view, view->mapFromGlobal(group->pageRectGlobal().center()));
        QTRY_COMPARE(sheet->width(), foldedW);

        // Dragging outward from icon-only unfolds to minimumVerticalTabWidth.
        const QPoint foldedEdge = edgePos();
        const QPoint pastUnfold(foldedEdge.x() + int(std::lround((threshold + 15 - foldedW) * sign)), foldedEdge.y());
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, foldedEdge);
        QTest::mouseMove(view, pastUnfold);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, pastUnfold);
        QTRY_VERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, minimumVerticalTabWidth);
        QTRY_COMPARE(sheet->width(), least);

        // Releasing in the safety zone from a custom width settles at minimumVerticalTabWidth,
        // and dragging past the threshold from a custom width preserves that width.
        QVERIFY(f.manager.setGroupTabStrip(groupId, 290, false));
        QTRY_COMPARE(int(std::lround(sheet->width())), 290);
        const QPoint customEdge = edgePos();
        const QPoint inSafety(customEdge.x() + int(std::lround(((least + threshold) / 2 - 290) * sign)), customEdge.y());
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, customEdge);
        QTest::mouseMove(view, inSafety);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, inSafety);
        QTRY_VERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, minimumVerticalTabWidth);

        QVERIFY(f.manager.setGroupTabStrip(groupId, 290, false));
        QTRY_COMPARE(int(std::lround(sheet->width())), 290);
        const QPoint customEdge2 = edgePos();
        const QPoint customPastFold(customEdge2.x() + int(std::lround((threshold - 15 - 290) * sign)), customEdge2.y());
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, customEdge2);
        QTest::mouseMove(view, customPastFold);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, customPastFold);
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 290);
    }

    // Narrowing a window or one group in a split auto-folds its vertical tab
    // strip to icon-only without changing the user's saved fold state or width,
    // and widening restores it automatically.
    void verticalColumnAutoFoldsWhenTooNarrow_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("left") << TabBarPlacement::Left;
        QTest::newRow("right") << TabBarPlacement::Right;
    }

    void verticalColumnAutoFoldsWhenTooNarrow()
    {
        QFETCH(TabBarPlacement, placement);

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({900, 480});
        const auto first = f.addTab(window, QStringLiteral("First"));
        const auto groupId = f.manager.model().groupForTab(first);
        QVERIFY(f.manager.setGroupTabStrip(groupId, 280, false));

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QQuickItem* sheet = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (sheet = groupControl(view, group, QStringLiteral("TabSheet"))) && sheet->isVisible());
        const double foldedW = sheet->property("foldedWidth").toDouble();
        QTRY_COMPARE(int(std::lround(sheet->width())), 280);

        // Shrink the window below leastWidth + pageMinimumWidth: auto-folds visually, model untouched.
        QVERIFY(f.manager.resizeWindow(window, {320, 480}));
        QTRY_COMPARE(sheet->width(), foldedW);
        QVERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 280);
        QVERIFY(group->pageRectGlobal().width() >= group->pageMinimumWidth());

        // Widening back restores the expanded bar at the saved width.
        QVERIFY(f.manager.resizeWindow(window, {900, 480}));
        QTRY_COMPARE(int(std::lround(sheet->width())), 280);
        QVERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);

        // With two split groups, narrowing only the first group auto-folds it while
        // the wide sibling stays expanded; restoring the split restores the first.
        const auto second = f.manager.addTabToNewGroup(window, {QStringLiteral("Second")}, groupId, Placement::Right);
        const auto otherGroupId = f.manager.model().groupForTab(second);
        GroupItem* otherGroup = nullptr;
        QQuickItem* otherSheet = nullptr;
        QTRY_VERIFY((otherGroup = f.dock(window)->group(otherGroupId))
                    && (otherSheet = groupControl(view, otherGroup, QStringLiteral("TabSheet"))) && otherSheet->isVisible());
        QTRY_VERIFY(sheet->width() > foldedW && otherSheet->width() > foldedW);

        const auto splitId = f.manager.model().window(window)->central->id;
        QVERIFY(f.manager.execute(QStringLiteral("layout.setRatio"), {{"node", splitId}, {"ratio", 0.3}}, window));
        QTRY_COMPARE(sheet->width(), foldedW);
        QTRY_VERIFY(otherSheet->width() > foldedW);
        QVERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QVERIFY(!f.manager.model().group(otherGroupId)->tabStripIconsOnly);

        QVERIFY(f.manager.execute(QStringLiteral("layout.setRatio"), {{"node", splitId}, {"ratio", 0.5}}, window));
        QTRY_VERIFY(sheet->width() > foldedW);
        QTRY_VERIFY(otherSheet->width() > foldedW);

        // A user-folded group stays folded after shrinking and widening again.
        QVERIFY(f.manager.setGroupTabStrip(groupId, 280, true));
        QTRY_COMPARE(sheet->width(), foldedW);
        QVERIFY(f.manager.execute(QStringLiteral("layout.setRatio"), {{"node", splitId}, {"ratio", 0.3}}, window));
        QVERIFY(f.manager.execute(QStringLiteral("layout.setRatio"), {{"node", splitId}, {"ratio", 0.5}}, window));
        QTRY_COMPARE(sheet->width(), foldedW);
        QVERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
    }

    // Prevents pressing Escape or losing window focus mid-drag on a vertical
    // tab strip from committing the tentative width or fold state.
    void verticalColumnDragCancelRestoresWidthAndFoldState_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("left") << TabBarPlacement::Left;
        QTest::newRow("right") << TabBarPlacement::Right;
    }

    void verticalColumnDragCancelRestoresWidthAndFoldState()
    {
        QFETCH(TabBarPlacement, placement);
        const bool onRight = placement == TabBarPlacement::Right;
        const int sign = onRight ? -1 : 1;

        WorkspaceFixture f;
        auto appearance = f.manager.tabAppearance();
        appearance.centralPlacement = placement;
        QVERIFY(f.manager.setTabAppearance(appearance));

        const auto window = f.openWindow({940, 480});
        const auto tab = f.addTab(window, QStringLiteral("First"));
        f.addTab(window, QStringLiteral("Second"));
        const auto groupId = f.manager.model().groupForTab(tab);
        QVERIFY(f.manager.setGroupTabStrip(groupId, 290, false));

        auto* view = f.activateView(window);
        QVERIFY(view);
        GroupItem* group = nullptr;
        QQuickItem* sheet = nullptr;
        QTRY_VERIFY(f.dock(window) && (group = f.dock(window)->group(groupId))
                    && (sheet = groupControl(view, group, QStringLiteral("TabSheet"))) && sheet->isVisible());
        const double foldedW = sheet->property("foldedWidth").toDouble();
        const double threshold = sheet->property("foldThreshold").toDouble();
        QTRY_COMPARE(int(std::lround(sheet->width())), 290);
        const auto edgePos = [&] {
            return sheet->mapToScene(QPointF(onRight ? 0 : sheet->width(), sheet->height() / 2)).toPoint();
        };

        // Expanded -> drag past fold threshold -> Escape cancels and restores expanded width 290.
        const QPoint expandedEdge = edgePos();
        const QPoint pastFold(expandedEdge.x() + int(std::lround((threshold - 15 - 290) * sign)), expandedEdge.y());
        QTest::mouseMove(view, expandedEdge);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, expandedEdge);
        QTest::mouseMove(view, pastFold);
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QTest::keyClick(view, Qt::Key_Escape);
        QTest::mouseMove(view, pastFold + QPoint(4 * sign, 0));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, pastFold + QPoint(4 * sign, 0));
        QTRY_VERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 290);
        QTRY_COMPARE(int(std::lround(sheet->width())), 290);

        // Folded -> drag outward past unfold threshold -> WindowDeactivate cancels and restores folded state.
        QVERIFY(f.manager.setGroupTabStrip(groupId, 290, true));
        QTest::mouseMove(view, view->mapFromGlobal(group->pageRectGlobal().center()));
        QTRY_COMPARE(sheet->width(), foldedW);
        const QPoint foldedEdge = edgePos();
        const QPoint pastUnfold(foldedEdge.x() + int(std::lround((threshold + 20 - foldedW) * sign)), foldedEdge.y());
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, foldedEdge);
        QTest::mouseMove(view, pastUnfold);
        QTRY_VERIFY(!f.manager.model().group(groupId)->tabStripIconsOnly);
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(view, &deactivate);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, pastUnfold);
        QTRY_VERIFY(f.manager.model().group(groupId)->tabStripIconsOnly);
        QCOMPARE(f.manager.model().group(groupId)->tabStripWidth, 290);
        QTest::mouseMove(view, view->mapFromGlobal(group->pageRectGlobal().center()));
        QTRY_COMPARE(sheet->width(), foldedW);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickGroupTest, "quick-group", Gui)
#include "quick_group_test.moc"
