// SPDX-License-Identifier: MIT
// What moving panes, tabs and splits shows: bars, places and panels with
// their live content, and direction commands over real rectangles. The
// commands themselves are in tab-group and directional-navigation.
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick/dock_surface_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/split_tree_item.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
#include <cmath>

using namespace window_system;

namespace {
TabId add(WindowManager& manager, WindowId window, const QString& title, GroupId group = {})
{
    return manager.addTab(window, {title, "test.text", {}}, group);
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
    void paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy();
    void aSwappedPaneTakesItsContentAndBarAlong();
    void emptyWindowReceivesSamePaneAndSourceSharing();
    void aPressForgetsTheRowFocusCameFrom();
    void ratioCommandMovesOnlyItsOwnSplit_data();
    void ratioCommandMovesOnlyItsOwnSplit();
    void hidingAShownGroupLeavesItsPanelClosed();
};

void MovementTest::paneTransfersToAdjacentTabKeepBarsAndAdoptTargetPolicy()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto a = add(manager, window, "a");
    const auto b = add(manager, window, "b");
    const auto c = add(manager, window, "c");
    const auto source = c, target = a;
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
    QVERIFY(manager.execute("pane.moveToTab.next", {}, window));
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
    QVERIFY(manager.focusPane(target, pane));
    QVERIFY(manager.execute("pane.moveToTab.previous", {}, window));
    QCOMPARE(manager.model().tabForPane(pane), source);
}

void MovementTest::aSwappedPaneTakesItsContentAndBarAlong()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto tab = add(manager, window, "pane-grid");
    const auto tl = manager.model().tab(tab)->activePane;
    const auto tr = manager.splitPane(tab, tl, Placement::Right);
    const auto bl = manager.splitPane(tab, tl, Placement::Bottom);
    const auto br = manager.splitPane(tab, tr, Placement::Bottom);
    const auto [source, target] = std::pair{br, bl};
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
    const auto sourceSize = frameFor(sourceContent)->size();
    const auto sourceGlobal = frameFor(sourceContent)->mapToGlobal(QPoint());
    const auto targetGlobal = frameFor(targetContent)->mapToGlobal(QPoint());
    QVERIFY(manager.focusPane(tab, source));
    QVERIFY(manager.execute("pane.swap.right", {}, window));
    QCOMPARE(manager.model().tab(tab)->activePane, source);
    QTRY_COMPARE(frameFor(sourceContent)->mapToGlobal(QPoint()), targetGlobal);
    QTRY_COMPARE(frameFor(targetContent)->mapToGlobal(QPoint()), sourceGlobal);
    QTRY_COMPARE(frameFor(targetContent)->size(), sourceSize);
    QCOMPARE(sourceBar->parentItem(), frameFor(sourceContent));
    QCOMPARE(targetBar->parentItem(), frameFor(targetContent));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(source), sourceContent);
    QCOMPARE(workspace.content(target), targetContent);
    QVERIFY(manager.model().validate());
}

void MovementTest::emptyWindowReceivesSamePaneAndSourceSharing()
{
    WindowManager manager;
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

// From the top left, focus goes left past the panels put away there, around to
// the full-height group on the right. A click there forgets the row it came
// from, though the group already has focus, so left then reaches the taller
// group, which its middle faces.
void MovementTest::aPressForgetsTheRowFocusCameFrom()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto top = add(manager, window, "top-left"), right = add(manager, window, "full-height-right");
    QVERIFY(manager.moveTab(right, manager.model().groupForTab(top), Placement::Right));
    const auto bottom = add(manager, window, "bottom-left", manager.model().groupForTab(top));
    QVERIFY(manager.moveTab(bottom, manager.model().groupForTab(top), Placement::Bottom));
    const auto split = manager.model().window(window)->central->first->id;
    QVERIFY(manager.execute("layout.setRatio", {{"node", split}, {"ratio", .3}}, window));
    QVERIFY(manager.moveTabToEdge(add(manager, window, "hidden"), Edge::Left));
    QTRY_VERIFY(workspace.window(window));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    QVERIFY(manager.activateTab(top));
    QVERIFY(manager.execute("workspace.focusGroup.left", {}, window));
    QCOMPARE(manager.context(window).tab, right);
    const auto pane = manager.model().tab(right)->activePane;
    QTRY_VERIFY(workspace.content(pane) && workspace.content(pane)->isVisible());
    const auto* content = workspace.content(pane);
    QTest::mouseClick(content->window(), Qt::LeftButton, {}, content->mapToScene(QPointF(content->width() / 2, content->height() / 2)).toPoint());
    QVERIFY(manager.execute("workspace.focusGroup.left", {}, window));
    QCOMPARE(manager.context(window).tab, bottom);
}

void MovementTest::ratioCommandMovesOnlyItsOwnSplit_data()
{
    QTest::addColumn<bool>("tabSplit");
    QTest::newRow("tab-among-splits") << true;
    QTest::newRow("central-among-splits") << false;
}
// layout.setRatio moves the split it names, in place: the split, the frames
// and the content stay the same items, and every other split keeps its
// place. An invalid ratio changes nothing.
void MovementTest::ratioCommandMovesOnlyItsOwnSplit()
{
    QFETCH(bool, tabSplit);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto left = add(manager, window, "left");
    const auto right = add(manager, window, "right");
    QVERIFY(manager.moveTab(right, manager.model().groupForTab(left), Placement::Right));
    for (const auto tab : {left, right})
        QVERIFY(!manager.splitPane(tab, manager.model().tab(tab)->activePane, Placement::Bottom).isNull());
    const auto node = tabSplit ? manager.model().tab(left)->panes : manager.model().window(window)->central;
    const QVector<LayoutTree> others{manager.model().tab(right)->panes, tabSplit ? manager.model().window(window)->central : manager.model().tab(left)->panes};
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
    for (const auto& pane : manager.model().panes(right)) contents << workspace.content(pane);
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

// A group that is put away does not open there; choosing its tab does, with
// the same content.
void MovementTest::hidingAShownGroupLeavesItsPanelClosed()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto kept = add(manager, window, "kept"), tab = add(manager, window, "a");
    QVERIFY(manager.moveTab(tab, manager.model().groupForTab(kept), Placement::Right));
    const auto pane = manager.model().tab(tab)->activePane;
    QTRY_VERIFY(workspace.window(window));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    QTRY_VERIFY(workspace.content(pane) && workspace.content(pane)->isVisible());
    const QPointer<QQuickItem> content(workspace.content(pane));
    auto* dock = workspace.window(window)->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
    QVERIFY(manager.execute("group.hideEdge.left", {}, window));
    QTRY_VERIFY(!content->isVisible());
    QVERIFY(!dock->peek());
    QVERIFY(manager.activateTab(tab));
    QTRY_VERIFY(dock->peek() && content->isVisible());
    QCOMPARE(dock->peekTab(), tab); QCOMPARE(workspace.content(pane), content.data());
}

WINDOW_SYSTEM_TEST_MAIN(MovementTest, "movement", Gui)
#include "movement_test.moc"
