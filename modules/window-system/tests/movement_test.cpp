// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick/split_tree_item.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <cmath>

using namespace window_system;

namespace {
TabId add(WindowManager& manager, WindowId window, const QString& title, GroupId group = {})
{
    return manager.addTab(window, {title, "test.text", {}}, group);
}
struct Grid {
    TabId topLeft, topRight, bottomLeft, bottomRight;
};
Grid createGrid(WindowManager& manager, WindowId window)
{
    Grid result;
    result.topLeft = add(manager, window, "top-left");
    result.topRight = add(manager, window, "top-right");
    manager.moveTab(result.topRight, manager.model().groupForTab(result.topLeft), Placement::Right);
    result.bottomLeft = add(manager, window, "bottom-left", manager.model().groupForTab(result.topLeft));
    manager.moveTab(result.bottomLeft, manager.model().groupForTab(result.topLeft), Placement::Bottom);
    result.bottomRight = add(manager, window, "bottom-right", manager.model().groupForTab(result.topRight));
    manager.moveTab(result.bottomRight, manager.model().groupForTab(result.topRight), Placement::Bottom);
    return result;
}
QPair<TabId, TabId> wrapPair(const Grid& grid, Placement direction)
{
    if (direction == Placement::Left) return {grid.topLeft, grid.topRight};
    if (direction == Placement::Top) return {grid.topLeft, grid.bottomLeft};
    if (direction == Placement::Right) return {grid.bottomRight, grid.bottomLeft};
    return {grid.bottomRight, grid.topRight};
}
QString directionName(Placement direction)
{
    if (direction == Placement::Left) return "left";
    if (direction == Placement::Right) return "right";
    return direction == Placement::Top ? "up" : "down";
}
QQuickItem* frameFor(QQuickItem* content)
{
    return content->parentItem();
}
QRectF area(const QQuickItem* item)
{
    return {item->mapToScene(QPointF()), item->size()};
}
QQuickItem* bar()
{
    auto* item = new QQuickItem;
    item->setImplicitHeight(20);
    return item;
}
// Fixed rectangles for directional navigation to choose among.
class FixedGeometry final : public WindowPresenter {
public:
    QHash<GroupId, QRect> groups;
    QHash<PaneId, QRect> panes;
    void showWindow(WindowId) override {}
    bool isWindowMinimized(WindowId) const override { return false; }
    QRect normalGeometry(WindowId) const override { return {}; }
    bool isWindowMaximized(WindowId) const override { return false; }
    void restorePlacement(WindowId, QRect, bool) override {}
    bool moveWindow(WindowId, QPoint) override { return false; }
    bool resizeWindow(WindowId, QSize) override { return false; }
    bool setWindowState(WindowId, Qt::WindowState) override { return false; }
    QHash<GroupId, QRect> groupRects(WindowId) const override { return groups; }
    QHash<PaneId, QRect> paneRects(TabId) const override { return panes; }
    void revealTab(TabId) override {}
    bool prepareRestoredContent(const QHash<PaneId, TabOptions>&) override { return true; }
    void commitRestoredContent() override {}
};
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}
}

class MovementTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { settle(); }
    void reorderingWrapsWithinItsOwnSequence_data();
    void reorderingWrapsWithinItsOwnSequence();
    void paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy_data();
    void paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy();
    void directionalGroupTransfersWrapByVisibleGeometry_data();
    void directionalGroupTransfersWrapByVisibleGeometry();
    void paneSwapAndFocusWrapWithinCurrentTab_data();
    void paneSwapAndFocusWrapWithinCurrentTab();
    void groupFocusWrapsWithoutEnteringHiddenRail_data();
    void groupFocusWrapsWithoutEnteringHiddenRail();
    void existingWindowMovementIncludesBothKindsAndWraps_data();
    void existingWindowMovementIncludesBothKindsAndWraps();
    void emptyWindowReceivesSamePaneAndSourceSharing();
    void commandParametersAndInvalidCallsAreAtomic();
    void tLayoutNavigationRetainsOrthogonalAnchor_data();
    void tLayoutNavigationRetainsOrthogonalAnchor();
    void directionalTiesFollowStableModelOrder();
    void ratioCommandMovesOnlyItsOwnSplit_data();
    void ratioCommandMovesOnlyItsOwnSplit();
    void splitterGapSelectsNearestProjection_data();
    void splitterGapSelectsNearestProjection();
};

void MovementTest::reorderingWrapsWithinItsOwnSequence_data()
{
    QTest::addColumn<int>("location");
    QTest::addColumn<bool>("forward");
    for (const auto location : {GroupLocation::Central, GroupLocation::Pinned, GroupLocation::AutoHide})
        for (const bool forward : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("location-%1-forward-%2").arg(int(location)).arg(forward))) << int(location) << forward;
}
void MovementTest::reorderingWrapsWithinItsOwnSequence()
{
    QFETCH(int, location);
    QFETCH(bool, forward);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto a = add(manager, window, "a");
    const auto b = add(manager, window, "b");
    const auto c = add(manager, window, "c");
    if (location != int(GroupLocation::Central)) {
        QVERIFY(manager.moveTabToEdge(a, Edge::Left, location == int(GroupLocation::Pinned)));
        const auto group = manager.model().groupForTab(a);
        QVERIFY(manager.moveTab(b, group));
        QVERIFY(manager.moveTab(c, group));
    }
    const auto source = forward ? c : a;
    const auto pane = manager.model().tab(source)->activePane;
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto content = workspace.content(pane);
    const auto group = manager.model().groupForTab(source);
    QVERIFY(manager.activateTab(source));
    const auto command = forward ? "workspace.reorderTab.next" : "workspace.reorderTab.previous";
    QVERIFY(manager.execute(command, {}, window));
    const auto expected = forward ? QVector<TabId>{c, a, b} : QVector<TabId>{b, c, a};
    QCOMPARE(manager.model().group(group)->tabs, expected);
    QCOMPARE(manager.model().tab(source)->activePane, pane);
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(pane), content);
    QVERIFY(manager.model().validate());
}

void MovementTest::paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy_data()
{
    QTest::addColumn<bool>("forward");
    QTest::newRow("left-wrap") << false;
    QTest::newRow("right-wrap") << true;
}
void MovementTest::paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy()
{
    QFETCH(bool, forward);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto a = add(manager, window, "a");
    const auto b = add(manager, window, "b");
    const auto c = add(manager, window, "c");
    const auto source = forward ? c : a;
    const auto target = forward ? a : c;
    const auto pane = manager.model().tab(source)->activePane;
    const auto retained = manager.splitPane(source, pane, Placement::Right);
    QVERIFY(manager.setTabTopBarSharing(target, PaneBarSharing::PerPane));
    QVERIFY(manager.setTabBottomBarSharing(target, PaneBarSharing::Shared));
    QVERIFY(manager.activateTab(source));
    QTRY_VERIFY(workspace.window(window));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    QTRY_VERIFY(workspace.content(pane));
    const QPointer<QQuickItem> content = workspace.content(pane);
    QPointer<QQuickItem> top = bar(), bottom = bar(), tabTop = bar();
    QVERIFY(workspace.setPaneBar(pane, top, true));
    QVERIFY(workspace.setPaneBar(pane, bottom, false));
    QVERIFY(workspace.setTabBar(source, tabTop, true));
    QVERIFY(manager.focusPane(source, pane));
    QVERIFY(manager.execute(forward ? "pane.moveToTab.next" : "pane.moveToTab.previous", {}, window));
    QCOMPARE(manager.model().tabForPane(pane), target);
    QCOMPARE(manager.model().panes(source), QVector<PaneId>{retained});
    QCOMPARE(manager.model().tab(target)->activePane, pane);
    QCOMPARE(manager.tabOptions(target).topBarSharing, PaneBarSharing::PerPane);
    QCOMPARE(manager.tabOptions(target).bottomBarSharing, PaneBarSharing::Shared);
    settle();
    QCOMPARE(workspace.content(pane), content.data());
    QVERIFY(top && bottom && tabTop);
    // The pane brings its own bars; the target's per-pane top bar sits over
    // the pane alone. The source tab's bar stays with the source tab.
    QTRY_VERIFY(top->isVisible() && bottom->isVisible());
    QTRY_COMPARE(area(top).left(), area(content).left());
    QCOMPARE(area(top).width(), area(content).width());
    QVERIFY(area(top).bottom() <= area(content).top());
    QTRY_VERIFY(!tabTop->isVisible());
    QVERIFY(manager.activateTab(source));
    QTRY_VERIFY(tabTop->isVisible());
    QCOMPARE(manager.model().group(manager.model().groupForTab(source))->tabs, (QVector<TabId>{a, b, c}));
}

void MovementTest::directionalGroupTransfersWrapByVisibleGeometry_data()
{
    QTest::addColumn<int>("direction");
    QTest::addColumn<bool>("paneTransfer");
    for (const auto direction : {Placement::Left, Placement::Right, Placement::Top, Placement::Bottom})
        for (const bool pane : {false, true})
            QTest::newRow(qPrintable(directionName(direction) + (pane ? "-pane" : "-tab"))) << int(direction) << pane;
}
void MovementTest::directionalGroupTransfersWrapByVisibleGeometry()
{
    QFETCH(int, direction);
    QFETCH(bool, paneTransfer);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto grid = createGrid(manager, window);
    const auto [source, target] = wrapPair(grid, static_cast<Placement>(direction));
    const auto sourceGroup = manager.model().groupForTab(source);
    const auto targetGroup = manager.model().groupForTab(target);
    const auto keepTab = add(manager, window, "keep-source-group", sourceGroup);
    const auto pane = manager.model().tab(source)->activePane;
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto content = workspace.content(pane);
    PaneId keptPane;
    if (paneTransfer) keptPane = manager.splitPane(source, pane, Placement::Right);
    const auto hidden = add(manager, window, "hidden");
    QVERIFY(manager.moveTabToEdge(hidden, Edge::Left));
    const auto hiddenGroup = manager.model().groupForTab(hidden);
    QTRY_VERIFY(workspace.window(window));
    manager.showWindow(window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    QVERIFY(manager.activateTab(source));
    QVERIFY(manager.focusPane(source, pane));
    QVERIFY(manager.execute((paneTransfer ? "pane.moveToGroup." : "workspace.moveTabToGroup.") + directionName(static_cast<Placement>(direction)), {}, window));
    if (paneTransfer) {
        QCOMPARE(manager.model().tabForPane(pane), target);
        QCOMPARE(manager.model().panes(source), QVector<PaneId>{keptPane});
    } else {
        QCOMPARE(manager.model().groupForTab(source), targetGroup);
        QCOMPARE(manager.model().group(sourceGroup)->tabs, QVector<TabId>{keepTab});
    }
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(pane), content);
    QCOMPARE(manager.model().groupForTab(hidden), hiddenGroup);
    QCOMPARE(manager.model().group(manager.model().groupForTab(hidden))->location, GroupLocation::AutoHide);
    QVERIFY(manager.model().validate());
}

void MovementTest::paneSwapAndFocusWrapWithinCurrentTab_data()
{
    QTest::addColumn<int>("direction");
    for (const auto direction : {Placement::Left, Placement::Right, Placement::Top, Placement::Bottom})
        QTest::newRow(qPrintable(directionName(direction))) << int(direction);
}
void MovementTest::paneSwapAndFocusWrapWithinCurrentTab()
{
    QFETCH(int, direction);
    const auto placement = static_cast<Placement>(direction);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto tab = add(manager, window, "pane-grid");
    const auto tl = manager.model().tab(tab)->activePane;
    const auto tr = manager.splitPane(tab, tl, Placement::Right);
    const auto bl = manager.splitPane(tab, tl, Placement::Bottom);
    const auto br = manager.splitPane(tab, tr, Placement::Bottom);
    const auto [source, target] = wrapPair({tl, tr, bl, br}, placement);
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto sourceContent = workspace.content(source);
    const auto targetContent = workspace.content(target);
    QPointer<QQuickItem> sourceBar = new QQuickItem;
    sourceBar->setImplicitHeight(20);
    QPointer<QQuickItem> targetBar = new QQuickItem;
    targetBar->setImplicitHeight(20);
    QVERIFY(workspace.setPaneBar(source, sourceBar, true));
    QVERIFY(workspace.setPaneBar(target, targetBar, true));
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::PerPane));
    QTRY_VERIFY(workspace.window(window));
    manager.showWindow(window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    const auto sourceRect = QRectF(frameFor(sourceContent)->position(), frameFor(sourceContent)->size());
    const auto sourceGlobal = frameFor(sourceContent)->mapToGlobal(QPoint());
    const auto targetGlobal = frameFor(targetContent)->mapToGlobal(QPoint());
    QVERIFY(manager.focusPane(tab, source));
    QVERIFY(manager.execute("pane.focus." + directionName(placement), {}, window));
    QCOMPARE(manager.model().tab(tab)->activePane, target);
    QVERIFY(manager.focusPane(tab, source));
    QVERIFY(manager.execute("pane.swap." + directionName(placement), {}, window));
    settle();
    QCOMPARE(manager.model().tab(tab)->activePane, source);
    QCOMPARE(frameFor(sourceContent)->mapToGlobal(QPoint()), targetGlobal);
    QCOMPARE(frameFor(targetContent)->mapToGlobal(QPoint()), sourceGlobal);
    QCOMPARE(frameFor(targetContent)->size(), sourceRect.size());
    QCOMPARE(sourceBar->parentItem(), frameFor(sourceContent));
    QCOMPARE(targetBar->parentItem(), frameFor(targetContent));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(source), sourceContent);
    QCOMPARE(workspace.content(target), targetContent);
    QVERIFY(manager.model().validate());
}

void MovementTest::groupFocusWrapsWithoutEnteringHiddenRail_data()
{
    QTest::addColumn<int>("direction");
    for (const auto direction : {Placement::Left, Placement::Right, Placement::Top, Placement::Bottom})
        QTest::newRow(qPrintable(directionName(direction))) << int(direction);
}
void MovementTest::groupFocusWrapsWithoutEnteringHiddenRail()
{
    QFETCH(int, direction);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto grid = createGrid(manager, window);
    const auto [source, target] = wrapPair(grid, static_cast<Placement>(direction));
    const auto hidden = add(manager, window, "hidden");
    QVERIFY(manager.moveTabToEdge(hidden, Edge::Left));
    QTRY_VERIFY(workspace.window(window));
    manager.showWindow(window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    QVERIFY(manager.activateTab(source));
    QVERIFY(manager.execute("workspace.focusGroup." + directionName(static_cast<Placement>(direction)), {}, window));
    QCOMPARE(manager.context(window).tab, target);
    QVERIFY(manager.context(window).tab != hidden);
}

void MovementTest::existingWindowMovementIncludesBothKindsAndWraps_data()
{
    QTest::addColumn<bool>("paneTransfer");
    QTest::addColumn<bool>("floating");
    QTest::addColumn<bool>("forward");
    for (const bool pane : {false, true}) for (const bool floating : {false, true}) for (const bool forward : {false, true})
        QTest::newRow(qPrintable(QStringLiteral("pane-%1-floating-%2-forward-%3").arg(pane).arg(floating).arg(forward))) << pane << floating << forward;
}
void MovementTest::existingWindowMovementIncludesBothKindsAndWraps()
{
    QFETCH(bool, paneTransfer);
    QFETCH(bool, floating);
    QFETCH(bool, forward);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto first = manager.createWindow();
    const auto middle = manager.createWindow();
    const auto last = manager.createWindow(floating ? WindowKind::Floating : WindowKind::Workbench, {}, first);
    const auto sourceWindow = forward ? last : first;
    const auto targetWindow = forward ? first : last;
    add(manager, middle, "middle");
    const auto targetTab = add(manager, targetWindow, "target");
    const auto source = add(manager, sourceWindow, "source");
    const auto pane = manager.model().tab(source)->activePane;
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QPointer<QQuickItem> content = workspace.content(pane);
    QPointer<QQuickItem> bar = new QQuickItem;
    bar->setImplicitHeight(20);
    QVERIFY(workspace.setPaneBar(pane, bar, true));
    if (paneTransfer) QVERIFY(!manager.splitPane(source, pane, Placement::Right).isNull());
    manager.showWindow(sourceWindow);
    QVERIFY(manager.activateTab(source));
    QVERIFY(manager.focusPane(source, pane));
    const auto command = QString(paneTransfer ? "pane.moveToWindow." : "workspace.moveTabToWindow.") + (forward ? "next" : "previous");
    QVERIFY(manager.execute(command, {}, sourceWindow));
    settle();
    const auto destination = manager.model().tabForPane(pane);
    QCOMPARE(manager.model().group(manager.model().groupForTab(destination))->windowId, targetWindow);
    QCOMPARE(destination, paneTransfer ? targetTab : source);
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(pane), content.data());
    QVERIFY(bar);
    QCOMPARE(bar->window(), workspace.window(targetWindow));
    QCOMPARE(manager.model().tab(destination)->activePane, pane);
    if (floating && forward && !paneTransfer) QVERIFY(!manager.model().window(sourceWindow));
    QVERIFY(manager.model().validate());
}

void MovementTest::emptyWindowReceivesSamePaneAndSourceSharing()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto sourceWindow = manager.createWindow(WindowKind::Floating, {}, root);
    const auto source = add(manager, sourceWindow, "only-pane");
    const auto pane = manager.model().tab(source)->activePane;
    QTRY_VERIFY(workspace.content(pane));
    const QPointer<QQuickItem> content = workspace.content(pane);
    QPointer<QQuickItem> paneBar = bar();
    QVERIFY(workspace.setPaneBar(pane, paneBar, true));
    QVERIFY(manager.setTabTopBarSharing(source, PaneBarSharing::PerPane));
    QVERIFY(manager.movePaneToWindow(source, pane, root));
    settle();
    const auto destination = manager.model().tabForPane(pane);
    QVERIFY(destination != source);
    QVERIFY(!manager.model().window(sourceWindow));
    QVERIFY(!manager.model().tab(source));
    QCOMPARE(manager.tabOptions(destination).topBarSharing, PaneBarSharing::PerPane);
    QCOMPARE(workspace.content(pane), content.data());
    QTRY_VERIFY(!workspace.window(sourceWindow));
    QTRY_VERIFY(paneBar && paneBar->window() == workspace.window(root));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(root)));
    QTRY_VERIFY(paneBar->isVisible());
    QTRY_COMPARE(area(paneBar).left(), area(content).left());
    QVERIFY(area(paneBar).bottom() <= area(content).top());
}

void MovementTest::commandParametersAndInvalidCallsAreAtomic()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto source = add(manager, root, "source");
    const auto pane = manager.model().tab(source)->activePane;
    const auto retained = manager.splitPane(source, pane, Placement::Right);
    const auto targetWindow = manager.createWindow(WindowKind::Floating, {}, root);
    const auto target = add(manager, targetWindow, "target");
    const auto targetPane = manager.model().tab(target)->activePane;
    int closeCalls = 0;
    manager.setCloseGuard([&](const QVector<TabId>&) { ++closeCalls; return false; });
    QVERIFY(manager.activateTab(source));
    QVERIFY(manager.focusPane(source, pane));
    QVERIFY(manager.execute("pane.moveToTab", {{"targetTab", target}, {"targetPane", targetPane}, {"placement", int(Placement::Bottom)}}, root));
    QCOMPARE(manager.model().tabForPane(pane), target);
    QCOMPARE(manager.model().panes(source), QVector<PaneId>{retained});
    QCOMPARE(closeCalls, 0);
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto snapshot = manager.saveLayout();
    QVERIFY(!manager.movePane(source, retained, source));
    QVERIFY(!manager.movePaneToWindow(source, retained, root));
    QVERIFY(!manager.moveTabToAdjacentGroup(source, Placement::Center));
    QVERIFY(!manager.swapPanes(target, pane, retained));
    QVERIFY(!manager.movePane(source, retained, target, {}, static_cast<Placement>(99)));
    QCOMPARE(manager.saveLayout(), snapshot);
    QVERIFY(manager.execute("pane.moveToWindow", {{"tab", source}, {"pane", retained}, {"targetWindow", targetWindow}}, root));
    QCOMPARE(manager.model().tabForPane(retained), target);
    QVERIFY(!manager.model().tab(source));
    QCOMPARE(closeCalls, 0);
    QVERIFY(manager.execute("workspace.moveTabToWindow", {{"tab", target}, {"targetWindow", root}}, targetWindow));
    QCOMPARE(manager.model().group(manager.model().groupForTab(target))->windowId, root);
    QVERIFY(manager.model().validate());
}

void MovementTest::tLayoutNavigationRetainsOrthogonalAnchor_data()
{
    QTest::addColumn<bool>("panes");
    QTest::newRow("group-layer") << false;
    QTest::newRow("pane-layer") << true;
}
void MovementTest::tLayoutNavigationRetainsOrthogonalAnchor()
{
    QFETCH(bool, panes);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto firstTab = add(manager, window, "top-left");
    const auto topPane = manager.model().tab(firstTab)->activePane;
    PaneId rightPane, bottomPane;
    TabId rightTab = firstTab, bottomTab = firstTab;
    QUuid verticalSplit;
    if (panes) {
        rightPane = manager.splitPane(firstTab, topPane, Placement::Right);
        bottomPane = manager.splitPane(firstTab, topPane, Placement::Bottom);
        verticalSplit = manager.model().tab(firstTab)->panes->first->id;
    } else {
        rightTab = add(manager, window, "full-height-right");
        QVERIFY(manager.moveTab(rightTab, manager.model().groupForTab(firstTab), Placement::Right));
        bottomTab = add(manager, window, "bottom-left", manager.model().groupForTab(firstTab));
        QVERIFY(manager.moveTab(bottomTab, manager.model().groupForTab(firstTab), Placement::Bottom));
        rightPane = manager.model().tab(rightTab)->activePane;
        bottomPane = manager.model().tab(bottomTab)->activePane;
        verticalSplit = manager.model().window(window)->central->first->id;
    }
    QVERIFY(manager.execute("layout.setRatio", {{"node", verticalSplit}, {"ratio", .3}}, window));
    QTRY_VERIFY(workspace.window(window));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    auto focus = [&](TabId tab, PaneId pane) { QVERIFY(manager.activateTab(tab)); QVERIFY(manager.focusPane(tab, pane)); };
    auto active = [&] { return panes ? manager.context(window).pane : manager.context(window).tab; };
    const auto prefix = panes ? QStringLiteral("pane.focus.") : QStringLiteral("workspace.focusGroup.");
    focus(firstTab, topPane);
    QVERIFY(manager.execute(prefix + "right", {}, window));
    QCOMPARE(active(), panes ? rightPane : rightTab);
    QVERIFY(manager.execute(prefix + "left", {}, window));
    QCOMPARE(active(), panes ? topPane : firstTab);
    // The same full-height target must return to the originating row.
    focus(bottomTab, bottomPane);
    QVERIFY(manager.execute(prefix + "right", {}, window));
    QVERIFY(manager.execute(prefix + "left", {}, window));
    QCOMPARE(active(), panes ? bottomPane : bottomTab);
    // Axis change starts a fresh channel at the newly focused rectangle.
    focus(firstTab, topPane);
    QVERIFY(manager.execute(prefix + "down", {}, window));
    QCOMPARE(active(), panes ? bottomPane : bottomTab);
    QVERIFY(manager.execute(prefix + "right", {}, window));
    QVERIFY(manager.execute(prefix + "left", {}, window));
    QCOMPARE(active(), panes ? bottomPane : bottomTab);
    // A click on the tall column discards the old top-row anchor, even
    // though that column already has focus.
    focus(firstTab, topPane);
    QVERIFY(manager.execute(prefix + "right", {}, window));
    QTRY_VERIFY(workspace.content(rightPane) && workspace.content(rightPane)->isVisible());
    const auto* right = workspace.content(rightPane);
    QTest::mouseClick(right->window(), Qt::LeftButton, {}, right->mapToScene(QPointF(right->width() / 2, right->height() / 2)).toPoint());
    QVERIFY(manager.execute(prefix + "left", {}, window));
    QCOMPARE(active(), panes ? bottomPane : bottomTab);
}

void MovementTest::directionalTiesFollowStableModelOrder()
{
    // Use an exact geometric tie so random UUID/QHash ordering cannot choose
    // the target. The layout's top group precedes its bottom group.
    for (int attempt = 0; attempt < 8; ++attempt) {
        WindowManager manager(WindowManager::Presentation::External);
        FixedGeometry geometry;
        manager.setPresenter(&geometry);
        const auto window = manager.createWindow();
        const auto top = add(manager, window, "top");
        const auto right = add(manager, window, "right");
        QVERIFY(manager.moveTab(right, manager.model().groupForTab(top), Placement::Right));
        const auto bottom = add(manager, window, "bottom", manager.model().groupForTab(top));
        QVERIFY(manager.moveTab(bottom, manager.model().groupForTab(top), Placement::Bottom));
        const auto pane = manager.model().tab(right)->activePane;
        QVERIFY(!manager.splitPane(right, pane, Placement::Right).isNull());
        geometry.groups = {{manager.model().groupForTab(top), QRect(100, 100, 200, 200)},
                           {manager.model().groupForTab(bottom), QRect(100, 300, 200, 200)},
                           {manager.model().groupForTab(right), QRect(400, 200, 200, 200)}};
        QVERIFY(manager.movePaneToAdjacentGroup(right, pane, Placement::Left));
        QCOMPARE(manager.model().tabForPane(pane), top);
        QVERIFY(manager.model().validate());
        manager.setPresenter(nullptr);
    }
}

void MovementTest::ratioCommandMovesOnlyItsOwnSplit_data()
{
    QTest::addColumn<int>("layout");
    QTest::newRow("groups") << 0;
    QTest::newRow("panes") << 1;
    QTest::newRow("tab-among-splits") << 2;
    QTest::newRow("central-among-splits") << 3;
}
// layout.setRatio moves the split it names, in place: the split, the frames
// and the content stay the same items, and every other split keeps its
// place. An invalid ratio changes nothing.
void MovementTest::ratioCommandMovesOnlyItsOwnSplit()
{
    QFETCH(int, layout);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto left = add(manager, window, "left");
    if (layout == 1) QVERIFY(!manager.splitPane(left, manager.model().tab(left)->activePane, Placement::Right).isNull());
    TabId right;
    if (layout != 1) {
        right = add(manager, window, "right");
        QVERIFY(manager.moveTab(right, manager.model().groupForTab(left), Placement::Right));
    }
    if (layout >= 2) for (const auto tab : {left, right})
        QVERIFY(!manager.splitPane(tab, manager.model().tab(tab)->activePane, Placement::Bottom).isNull());
    const auto node = layout == 1 || layout == 2 ? manager.model().tab(left)->panes : manager.model().window(window)->central;
    QVector<LayoutTree> others;
    if (layout >= 2) others = {manager.model().tab(right)->panes, layout == 2 ? manager.model().window(window)->central : manager.model().tab(left)->panes};
    QTRY_VERIFY(workspace.window(window));
    auto* view = workspace.window(window);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    const auto splitFor = [view](QUuid id) {
        for (auto* split : view->contentItem()->findChildren<quick::SplitTreeItem*>())
            if (split->isVisible() && !split->dividerRect(id).isEmpty()) return QPointer<quick::SplitTreeItem>(split);
        return QPointer<quick::SplitTreeItem>();
    };
    QTRY_VERIFY(splitFor(node->id));
    const auto split = splitFor(node->id);
    // A divider's place along its split, which a width change across it keeps.
    const auto place = [&](const LayoutTree& tree) {
        const auto divider = splitFor(tree->id)->dividerRect(tree->id);
        return tree->orientation == Qt::Horizontal ? divider.left() : divider.top();
    };
    QVector<int> before;
    for (const auto& other : others) before << place(other);
    QVector<QPointer<QQuickItem>> contents, frames;
    for (const auto& pane : manager.model().panes(left)) contents << workspace.content(pane);
    if (layout != 1) for (const auto& pane : manager.model().panes(right)) contents << workspace.content(pane);
    for (const auto& item : contents) { QVERIFY(item); frames << frameFor(item); }
    const auto extent = [&](QUuid item) {
        const auto rect = split->leafRect(item);
        return node->orientation == Qt::Horizontal ? rect.width() : rect.height();
    };
    for (const double ratio : {.3, .72}) {
        QVERIFY(manager.execute("layout.setRatio", {{"node", node->id}, {"ratio", ratio}}, window));
        QTRY_VERIFY(std::abs(double(extent(node->first->itemId)) / (extent(node->first->itemId) + extent(node->second->itemId)) - ratio)
            <= 2. / (extent(node->first->itemId) + extent(node->second->itemId)));
        QCOMPARE(splitFor(node->id), split);
        for (int index = 0; index < others.size(); ++index) QCOMPARE(place(others[index]), before[index]);
        for (int index = 0; index < contents.size(); ++index) {
            QVERIFY(contents[index]);
            QCOMPARE(frameFor(contents[index]), frames[index]);
        }
    }
    const auto snapshot = manager.saveLayout();
    const auto first = split->leafRect(node->first->itemId);
    QVERIFY(!manager.execute("layout.setRatio", {{"node", node->id}, {"ratio", 1.2}}, window));
    settle();
    QCOMPARE(split->leafRect(node->first->itemId), first);
    QCOMPARE(manager.saveLayout(), snapshot);
}

void MovementTest::splitterGapSelectsNearestProjection_data()
{
    QTest::addColumn<bool>("panes");
    QTest::addColumn<bool>("bottom");
    for (const bool panes : {false, true}) for (const bool bottom : {false, true})
        QTest::newRow(qPrintable(QStringLiteral("panes-%1-nearest-bottom-%2").arg(panes).arg(bottom))) << panes << bottom;
}
void MovementTest::splitterGapSelectsNearestProjection()
{
    QFETCH(bool, panes);
    QFETCH(bool, bottom);
    WindowManager manager(WindowManager::Presentation::External);
    FixedGeometry geometry;
    manager.setPresenter(&geometry);
    const auto window = manager.createWindow();
    const auto topTab = add(manager, window, "top");
    const auto topPane = manager.model().tab(topTab)->activePane;
    TabId rightTab = topTab, bottomTab = topTab;
    PaneId rightPane, bottomPane;
    if (panes) {
        rightPane = manager.splitPane(topTab, topPane, Placement::Right);
        bottomPane = manager.splitPane(topTab, topPane, Placement::Bottom);
    } else {
        rightTab = add(manager, window, "right");
        QVERIFY(manager.moveTab(rightTab, manager.model().groupForTab(topTab), Placement::Right));
        bottomTab = add(manager, window, "bottom", manager.model().groupForTab(topTab));
        QVERIFY(manager.moveTab(bottomTab, manager.model().groupForTab(topTab), Placement::Bottom));
        rightPane = manager.model().tab(rightTab)->activePane;
        bottomPane = manager.model().tab(bottomTab)->activePane;
    }
    // The right one faces the gap between the two on the left, a little
    // nearer the bottom one or exactly between them.
    const QRect upper(100, 100, 200, 200), lower(100, 304, 200, 200), beside(400, bottom ? 204 : 202, 200, 200);
    if (panes) geometry.panes = {{topPane, upper}, {bottomPane, lower}, {rightPane, beside}};
    else geometry.groups = {{manager.model().groupForTab(topTab), upper}, {manager.model().groupForTab(bottomTab), lower},
                            {manager.model().groupForTab(rightTab), beside}};
    QVERIFY(manager.activateTab(rightTab));
    QVERIFY(manager.focusPane(rightTab, rightPane));
    QVERIFY(manager.execute(panes ? "pane.focus.left" : "workspace.focusGroup.left", {}, window));
    QCOMPARE(panes ? manager.context(window).pane : manager.context(window).tab,
        panes ? (bottom ? bottomPane : topPane) : (bottom ? bottomTab : topTab));
    manager.setPresenter(nullptr);
}

QTEST_MAIN(MovementTest)
#include "movement_test.moc"
