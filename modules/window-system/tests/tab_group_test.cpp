// SPDX-License-Identifier: MIT
// Commands and calls that move, exchange, merge, sort, color and close tabs,
// panes and groups, as the manager carries them out without windows.
// Dimensions: explicit, next and directional targets; central, pinned and
// hidden groups; wrong arguments; observers that change the layout or
// destroy the manager. That live content follows is in
// quick-workspace-content, and what the screen shows in movement.
#include "fake_window_presenter.hpp"

#include <QCoreApplication>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;

namespace {
TabId add(WindowManager& manager, WindowId window, const QString& title, GroupId group = {})
{
    return manager.addTab(window, {title, QStringLiteral("test"), {}}, group);
}
const GroupRecord* groupOf(const WindowManager& manager, TabId tab)
{
    return manager.model().group(manager.model().groupForTab(tab));
}
} // namespace

class TabGroupTest final : public QObject {
    Q_OBJECT
private slots:
    // A new window starts with the host's own tab, so closing empty windows
    // does not take it back.
    void aNewWindowStartsWithItsHostTab()
    {
        WindowManager manager;
        const auto original = manager.createWindow(); add(manager, original, "old");
        auto behavior = manager.behavior(); behavior.closeEmptyWorkbench = true; manager.setBehavior(behavior);
        int created = 0;
        QVERIFY(manager.commands().add({"host.new", "new", "file", {}, {}, [&](const CommandContext& context) {
            ++created; return !add(manager, context.window, "new", context.group).isNull(); }}));
        QVERIFY(manager.setTabCreationCommands("host.new", {"host.new"}));
        QVERIFY(manager.execute("window.new", {}, original));
        QCoreApplication::processEvents();
        QCOMPARE(created, 1); QCOMPARE(manager.model().windows().size(), 2);
        const auto fresh = manager.model().windowOrder().last(); QVERIFY(fresh != original);
        QCOMPARE(manager.model().orderedTabs(fresh).size(), 1);
        QCOMPARE(manager.model().orderedTabs(original).size(), 1);
    }

    // The tab a new group was made for is returned even if an observer has
    // closed it, or destroyed the manager, by then.
    void aNewGroupReturnsItsTabWhateverObserversDo_data()
    {
        QTest::addColumn<bool>("destroyManager");
        QTest::newRow("close-new-tab") << false; QTest::newRow("destroy-manager") << true;
    }
    void aNewGroupReturnsItsTabWhateverObserversDo()
    {
        QFETCH(bool, destroyManager);
        auto manager = std::make_unique<WindowManager>();
        const auto window = manager->createWindow();
        const auto original = add(*manager, window, "original");
        TabId committed; bool handled = false, closed = false;
        connect(manager.get(), &WindowManager::layoutChanged, this, [&] {
            if (std::exchange(handled, true)) return;
            for (const auto tab : manager->model().orderedTabs(window)) if (tab != original) committed = tab;
            if (destroyManager) manager.reset(); else closed = manager->closeTab(committed);
        });
        const auto result = manager->addTabToNewGroup(window, {"new", "test", {}}, manager->model().groupForTab(original), Placement::Right);
        QVERIFY(handled && !result.isNull()); QCOMPARE(result, committed);
        if (destroyManager) { QVERIFY(!manager); return; }
        QVERIFY(closed && !manager->model().tab(result) && manager->model().tab(original)); QVERIFY(manager->model().validate());
    }

    void splittingAndNewWindowsSurviveManagerDestruction_data()
    {
        QTest::addColumn<QString>("command");
        QTest::newRow("adjacent-group") << QString("workspace.splitGroup.right");
        QTest::newRow("pane") << QString("pane.split.right");
        QTest::newRow("new-window") << QString("window.new");
    }
    void splittingAndNewWindowsSurviveManagerDestruction()
    {
        QFETCH(QString, command);
        auto manager = std::make_unique<WindowManager>();
        const auto window = manager->createWindow();
        add(*manager, window, "original");
        if (command == "window.new") {
            QVERIFY(manager->commands().add({"host.new", "new", "file", {}, {}, [&](const CommandContext&) { manager.reset(); return true; }}));
            QVERIFY(manager->setTabCreationCommands("host.new", {"host.new"}));
        } else connect(manager.get(), &WindowManager::layoutChanged, this, [&] { manager.reset(); });
        auto* raw = manager.get(); QVERIFY(!raw->execute(command, {}, window));
        QVERIFY(!manager);
    }

    void colorsAreSavedAndUnknownOnesRefused()
    {
        WindowManager manager;
        const auto window = manager.createWindow(); const auto tab = add(manager, window, "a");
        QVERIFY(manager.execute("tab.color.set", {{"color", "red"}}, window));
        QCOMPARE(manager.model().tab(tab)->colorId, QString("red"));
        const auto snapshot = manager.saveLayout();
        QVERIFY(!manager.setTabColor(tab, "missing")); QCOMPARE(manager.saveLayout(), snapshot);
        QVERIFY(manager.setTabColor(tab, {})); QVERIFY(manager.model().tab(tab)->colorId.isEmpty());
        WindowManager restored;
        QVERIFY(restored.restoreLayout(snapshot)); QCOMPARE(restored.model().tab(tab)->colorId, QString("red"));
    }

    void sortCommandsUseTheirOrder_data()
    {
        QTest::addColumn<QString>("order"); QTest::addColumn<QString>("expected");
        QTest::newRow("name-up") << "alphabeticalAscending" << "amnz";
        QTest::newRow("name-down") << "alphabeticalDescending" << "znma";
        QTest::newRow("opened-up") << "openedAscending" << "zamn";
        QTest::newRow("opened-down") << "openedDescending" << "nmaz";
        QTest::newRow("visited-up") << "visitedAscending" << "mnza";
        QTest::newRow("visited-down") << "visitedDescending" << "aznm";
    }
    void sortCommandsUseTheirOrder()
    {
        QFETCH(QString, order); QFETCH(QString, expected);
        WindowManager manager;
        const auto window = manager.createWindow();
        QHash<QString, TabId> tabs;
        for (const auto* title : {"z", "a", "m", "n"}) tabs.insert(title, add(manager, window, title));
        QVERIFY(manager.activateTab(tabs["z"])); QVERIFY(manager.activateTab(tabs["a"]));
        QVERIFY(manager.execute("group.sort." + order, {}, window));
        QString sorted;
        for (const auto tab : groupOf(manager, tabs["a"])->tabs) sorted += manager.model().tab(tab)->title;
        QCOMPARE(sorted, expected); QCOMPARE(groupOf(manager, tabs["a"])->activeTab, tabs["a"]);
        // A side orders all its put-away panels together, so a group there has no
        // order of its own to sort.
        QVERIFY(manager.execute("group.hideEdge.left", {}, window));
        QVERIFY(manager.activateTab(tabs["a"]));
        QVERIFY(!manager.execute("group.sort." + order, {}, window));
    }

    void reorderingWrapsWithinItsOwnSequence_data()
    {
        QTest::addColumn<bool>("putAway");
        QTest::newRow("strip-next") << false;
        QTest::newRow("side-previous") << true;
    }
    void reorderingWrapsWithinItsOwnSequence()
    {
        QFETCH(bool, putAway);
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b"), c = add(manager, window, "c");
        if (putAway) QVERIFY(manager.execute("group.hideEdge.left", {}, window));
        const auto source = putAway ? a : c;
        QVERIFY(manager.activateTab(source));
        QVERIFY(manager.execute(putAway ? "workspace.reorderTab.previous" : "workspace.reorderTab.next", {}, window));
        QCOMPARE(groupOf(manager, source)->tabs, putAway ? (QVector<TabId>{b, c, a}) : (QVector<TabId>{c, a, b}));
    }

    // A side has one order for all panels put away there, across their groups.
    void reorderingAtASideCrossesItsGroups()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b"), c = add(manager, window, "c");
        QVERIFY(manager.moveTabToEdge(a, Edge::Left));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a)));
        QVERIFY(manager.moveTabToEdge(c, Edge::Left));
        QVERIFY(manager.activateTab(a));
        const auto order = [&](const char* direction) {
            if (!manager.execute(QStringLiteral("workspace.reorderTab.") + direction, {}, window)) return QVector<TabId>{};
            return manager.model().autoHiddenTabs(window, Edge::Left);
        };
        QCOMPARE(order("previous"), (QVector<TabId>{b, c, a}));
        QCOMPARE(order("next"), (QVector<TabId>{a, b, c}));
        QCOMPARE(order("next"), (QVector<TabId>{b, a, c}));
        QCOMPARE(order("next"), (QVector<TabId>{b, c, a}));
        QCOMPARE(order("previous"), (QVector<TabId>{b, a, c}));
        QVERIFY(manager.model().validate());
    }

    // The commands apply to the tab they are run for. New tabs come after
    // the sticky ones even when they go to the beginning.
    void stickCommandsMoveATabToTheFrontAndBack()
    {
        WindowManager manager;
        auto behavior = manager.behavior(); behavior.newTabPosition = NewTabPosition::Beginning; manager.setBehavior(behavior);
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b");
        QVERIFY(manager.activateTab(b));
        auto context = manager.context(window);
        context.tab = a; context.pane = manager.model().tab(a)->activePane;
        const auto enabled = [&](const char* command) { return manager.commands().find(command)->enabled(context); };
        QVERIFY(enabled("tab.stick")); QVERIFY(!enabled("tab.unstick"));
        QVERIFY(manager.executeInContext("tab.stick", context));
        QVERIFY(manager.isTabSticky(a) && !manager.isTabSticky(b));
        QVERIFY(!enabled("tab.stick")); QVERIFY(enabled("tab.unstick"));
        const auto created = add(manager, window, "new");
        QCOMPARE(groupOf(manager, a)->tabs, (QVector<TabId>{a, created, b}));
        WindowManager restored;
        QVERIFY(restored.restoreLayout(manager.saveLayout()));
        QVERIFY(restored.isTabSticky(a) && !restored.isTabSticky(created));
        QVERIFY(manager.executeInContext("tab.unstick", context));
        QVERIFY(!manager.isTabSticky(a));
    }

    // The next and previous windows are those of either kind, around the
    // ends; a floating window goes with its last tab.
    void windowCommandsGoAroundEveryWindow()
    {
        WindowManager manager;
        const auto first = manager.createWindow(), middle = manager.createWindow();
        const auto last = manager.createWindow(WindowKind::Floating, {}, first);
        const auto target = add(manager, first, "target"); add(manager, middle, "middle");
        const auto tab = add(manager, last, "tab");
        const auto pane = manager.model().tab(tab)->activePane;
        QVERIFY(!manager.splitPane(tab, pane, Placement::Right).isNull());
        QVERIFY(manager.focusPane(tab, pane));
        QVERIFY(manager.execute("pane.moveToWindow.next", {}, last));
        QCOMPARE(manager.model().tabForPane(pane), target);
        QVERIFY(manager.execute("pane.moveToWindow.previous", {}, first));
        QCOMPARE(manager.model().tabForPane(pane), tab); QCOMPARE(manager.model().tab(tab)->activePane, pane);
        QVERIFY(manager.execute("workspace.moveTabToWindow.next", {}, last));
        QCOMPARE(groupOf(manager, tab)->windowId, first); QVERIFY(!manager.model().window(last));
        QVERIFY(manager.model().validate());
    }

    // Moving names its source and target; impossible moves change nothing,
    // and no move asks to close.
    void movesTakeExplicitTargetsAndRefuseImpossibleOnes()
    {
        WindowManager manager;
        const auto root = manager.createWindow();
        const auto source = add(manager, root, "source");
        const auto pane = manager.model().tab(source)->activePane;
        const auto retained = manager.splitPane(source, pane, Placement::Right);
        const auto targetWindow = manager.createWindow(WindowKind::Floating, {}, root);
        const auto target = add(manager, targetWindow, "target");
        int asked = 0;
        manager.setCloseGuard([&](const QVector<TabId>&) { ++asked; return false; });
        QVERIFY(manager.activateTab(source)); QVERIFY(manager.focusPane(source, pane));
        QVERIFY(manager.execute("pane.moveToTab", {{"targetTab", target}, {"targetPane", manager.model().tab(target)->activePane},
                                                   {"placement", int(Placement::Bottom)}}, root));
        QCOMPARE(manager.model().tabForPane(pane), target); QCOMPARE(manager.model().panes(source), QVector<PaneId>{retained});
        const auto snapshot = manager.saveLayout();
        QVERIFY(!manager.movePane(source, retained, source));
        QVERIFY(!manager.movePaneToWindow(source, retained, root));
        QVERIFY(!manager.moveTabToAdjacentGroup(source, Placement::Center));
        QVERIFY(!manager.swapPanes(target, pane, retained));
        QVERIFY(!manager.movePane(source, retained, target, {}, static_cast<Placement>(99)));
        QCOMPARE(manager.saveLayout(), snapshot);
        QVERIFY(manager.execute("pane.moveToWindow", {{"tab", source}, {"pane", retained}, {"targetWindow", targetWindow}}, root));
        QCOMPARE(manager.model().tabForPane(retained), target); QVERIFY(!manager.model().tab(source));
        QVERIFY(manager.execute("workspace.moveTabToWindow", {{"tab", target}, {"targetWindow", root}}, targetWindow));
        QCOMPARE(groupOf(manager, target)->windowId, root);
        QCOMPARE(asked, 0); QVERIFY(manager.model().validate());
    }

    void groupCommandsMoveBetweenEdgesWindowsAndGroups()
    {
        WindowManager manager;
        const auto root = manager.createWindow(), other = manager.createWindow();
        const auto tab = add(manager, root, "moved"), target = add(manager, other, "target");
        const auto id = manager.model().groupForTab(tab);
        const auto group = [&] { return manager.model().group(id); };
        QVERIFY(manager.execute("group.moveEdge.left", {}, root)); QCOMPARE(group()->location, GroupLocation::Pinned);
        const QVariantMap beside{{"targetGroup", manager.model().groupForTab(target)}, {"placement", int(Placement::Bottom)}};
        QVERIFY(manager.execute("group.moveToGroup", beside, root));
        QCOMPARE(group()->location, GroupLocation::Central); QCOMPARE(group()->windowId, other);
        QCOMPARE(manager.context(other).group, id);
        QVERIFY(manager.execute("group.moveEdge.down", {}, other)); QCOMPARE(group()->edge, Edge::Bottom);
        QVERIFY(manager.execute("group.detachFloating", {}, other));
        const auto floating = group()->windowId;
        QCOMPARE(manager.model().window(floating)->kind, WindowKind::Floating); QCOMPARE(group()->location, GroupLocation::Central);
        QVERIFY(manager.execute("group.moveWindow", {{"targetWindow", root}}, floating)); QVERIFY(!manager.model().window(floating));
        QVERIFY(manager.execute("group.detachWorkbench", {}, root));
        const auto workbench = group()->windowId; QCOMPARE(manager.model().window(workbench)->kind, WindowKind::Workbench);
        QVERIFY(manager.execute("group.hideEdge.right", {}, workbench)); QCOMPARE(group()->location, GroupLocation::AutoHide);
        // Put-away panels have no visible group to exchange.
        const auto before = manager.saveLayout(); QVERIFY(!manager.execute("group.swap", beside, workbench)); QCOMPARE(manager.saveLayout(), before);
        QCOMPARE(manager.model().groupForTab(tab), id); QVERIFY(manager.model().validate());
    }

    void groupsExchangeAndMergeWithAnExplicitTarget()
    {
        WindowManager manager;
        const auto first = manager.createWindow(), second = manager.createWindow();
        const auto a = add(manager, first, "a"), b = add(manager, first, "b"), t = add(manager, second, "t");
        QVERIFY(manager.moveTabToEdge(t, Edge::Right, true));
        const auto source = manager.model().groupForTab(a), target = manager.model().groupForTab(t);
        auto context = manager.context(first); context.args = {{"targetGroup", target}};
        QVERIFY(manager.executeInContext("group.swap", context));
        QCOMPARE(manager.model().group(source)->windowId, second); QCOMPARE(manager.model().group(source)->location, GroupLocation::Pinned);
        QCOMPARE(manager.model().group(target)->windowId, first); QCOMPARE(manager.model().group(target)->location, GroupLocation::Central);
        context.window = second; context.args = {{"targetGroup", target}, {"insertionIndex", 0}};
        QVERIFY(manager.executeInContext("group.merge", context)); QVERIFY(!manager.model().group(source));
        QCOMPARE(manager.model().group(target)->tabs, QVector<TabId>({a, b, t})); QCOMPARE(manager.model().group(target)->activeTab, b);
        QVERIFY(manager.model().validate());
    }

    // Directional exchanges and merges reach a pinned neighbor: exchanged,
    // the groups take each other's place, and merged tabs go to the end.
    void directionsReachPinnedNeighbors()
    {
        FakeWindowPresenter presenter;
        WindowManager manager;
        manager.setPresenter(&presenter);
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b"), side = add(manager, window, "side");
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a), Placement::Right));
        QVERIFY(manager.moveTabToEdge(side, Edge::Left, true));
        const auto left = manager.model().groupForTab(a), right = manager.model().groupForTab(b), pinned = manager.model().groupForTab(side);
        presenter.groups = {{pinned, {0, 0, 100, 100}}, {left, {100, 0, 100, 100}}, {right, {200, 0, 100, 100}}};
        QVERIFY(manager.activateTab(a));
        QVERIFY(manager.execute("group.swap.left", {}, window));
        QCOMPARE(manager.model().centralGroups(window), (QVector<GroupId>{pinned, right}));
        QCOMPARE(manager.model().group(pinned)->location, GroupLocation::Central);
        QCOMPARE(manager.model().group(left)->location, GroupLocation::Pinned); QCOMPARE(manager.model().group(left)->edge, Edge::Left);
        presenter.groups = {{left, {0, 0, 100, 100}}, {pinned, {100, 0, 100, 100}}, {right, {200, 0, 100, 100}}};
        QVERIFY(manager.activateTab(side));
        QVERIFY(manager.execute("group.merge.left", {}, window));
        QVERIFY(!manager.model().group(pinned));
        QCOMPARE(manager.model().group(left)->tabs, QVector<TabId>({a, side})); QCOMPARE(manager.model().group(left)->activeTab, side);
        QCOMPARE(manager.model().group(left)->location, GroupLocation::Pinned); QVERIFY(manager.model().validate());
        manager.setPresenter(nullptr);
    }

    void closingAGroupAsksAboutItsTabs()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b");
        const auto group = manager.model().groupForTab(a);
        const auto original = manager.saveLayout();
        QVector<TabId> asked;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) { asked = tabs; return false; });
        QVERIFY(!manager.closeGroup(group)); QCOMPARE(asked, QVector<TabId>({a, b})); QCOMPARE(manager.saveLayout(), original);
        // A change that keeps the approved tabs does not stop the close.
        manager.setCloseGuard([&](const QVector<TabId>&) { return manager.setTabColor(a, "red"); });
        QVERIFY(manager.execute("group.close", {}, window)); QVERIFY(!manager.model().group(group));
    }

    // A detached group's window takes the bars last chosen for its kind.
    void detachedGroupsTakeTheirKindsBars_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("floating") << true; QTest::newRow("workbench") << false;
    }
    void detachedGroupsTakeTheirKindsBars()
    {
        QFETCH(bool, floating);
        WindowManager manager;
        const auto source = manager.createWindow();
        const auto first = add(manager, source, "first"), second = add(manager, source, "second");
        const auto group = manager.model().groupForTab(first);
        const auto otherWorkbench = manager.createWindow(); add(manager, otherWorkbench, "workbench");
        const auto otherFloating = manager.createWindow(WindowKind::Floating, {}, source); add(manager, otherFloating, "floating");
        const BarVisibility workbenchBars{false, true, false, true}, floatingBars{true, false, true, false};
        for (const auto& [window, bars] : {std::pair{otherWorkbench, workbenchBars}, std::pair{otherFloating, floatingBars}})
            QVERIFY(manager.setToolbarsVisible(window, bars.toolbars) && manager.setStatusBarVisible(window, bars.statusBar)
                && manager.setTabBarsVisible(window, bars.tabBars) && manager.setSideBarsVisible(window, bars.sideBars));
        QCOMPARE(manager.preferredBarVisibility(source), BarVisibility{});
        const auto created = manager.detachGroup(group, floating ? WindowKind::Floating : WindowKind::Workbench);
        QVERIFY(!created.isNull() && created != source);
        QCOMPARE(manager.model().window(created)->kind, floating ? WindowKind::Floating : WindowKind::Workbench);
        QCOMPARE(manager.barVisibility(created), floating ? floatingBars : workbenchBars);
        QCOMPARE(manager.model().group(group)->windowId, created); QCOMPARE(manager.model().group(group)->tabs, QVector<TabId>({first, second}));
        QVERIFY(manager.model().validate());
    }

    void wrongTargetNumbersChangeNothing_data()
    {
        QTest::addColumn<QString>("command"); QTest::addColumn<QString>("argument");
        QTest::newRow("merge") << QString("group.merge") << QString("insertionIndex");
        QTest::newRow("move") << QString("group.moveToGroup") << QString("placement");
    }
    void wrongTargetNumbersChangeNothing()
    {
        QFETCH(QString, command); QFETCH(QString, argument);
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "a"), b = add(manager, window, "b");
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a), Placement::Right));
        QVERIFY(manager.activateTab(a));
        const auto before = manager.saveLayout();
        for (const auto& wrong : {QVariant("not-a-number"), QVariant("1"), QVariant(true), QVariant(1.5), QVariant(1e30), QVariant(-2)}) {
            QVERIFY2(!manager.execute(command, {{"targetGroup", manager.model().groupForTab(b)}, {argument, wrong}}, window),
                     qPrintable(wrong.toString()));
            QCOMPARE(manager.saveLayout(), before);
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabGroupTest, "tab-group", Gui)
#include "tab_group_test.moc"
