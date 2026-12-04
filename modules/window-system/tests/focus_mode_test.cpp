// SPDX-License-Identifier: MIT
// Group and pane fullscreen and zen on a Quick workbench. Dimensions: the
// target's place (central, pinned, auto-hide, each edge, floating window),
// nested splits and shared bars, every content bar, two windows, changes
// inside a scope (another tab, a moved pane, a closed target, a sidebar
// click), hidden headers, the focus when bars hide, and a host changing the
// layout while a sidebar panel opens.
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/tab_content_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTest>
#include <memory>

using namespace window_system;

namespace {

// Host content that takes the keyboard.
class Editor final : public QQuickItem {
public:
    Editor() { setFlag(ItemAcceptsInputMethod); setActiveFocusOnTab(true); }
};

// A content bar of a fixed height.
QQuickItem* bar()
{
    auto* item = new QQuickItem;
    item->setImplicitHeight(22);
    item->setActiveFocusOnTab(true);
    return item;
}

bool shown(const QQuickItem* item)
{
    if (!item || !item->window() || item->width() <= 0 || item->height() <= 0) return false;
    for (auto* ancestor = item; ancestor; ancestor = ancestor->parentItem())
        if (!ancestor->isVisible()) return false;
    return true;
}

QRect globalArea(const QQuickItem* item) { return {item->mapToGlobal(QPointF()).toPoint(), item->size().toSize()}; }

// The dock inside its shown rails, in global coordinates.
QRect room(const quick::DockSurfaceItem* dock)
{
    auto available = globalArea(dock);
    const auto rails = dock->edgeBarRects();
    if (rails.contains(Edge::Left)) available.setLeft(rails.value(Edge::Left).right() + 1);
    if (rails.contains(Edge::Right)) available.setRight(rails.value(Edge::Right).left() - 1);
    if (rails.contains(Edge::Top)) available.setTop(rails.value(Edge::Top).bottom() + 1);
    if (rails.contains(Edge::Bottom)) available.setBottom(rails.value(Edge::Bottom).top() - 1);
    return available;
}

// `inner` lies inside `outer`, the same few pixels (the margin around group
// cards) from each side.
bool insetEqually(QRect inner, QRect outer)
{
    const int margin = inner.left() - outer.left();
    return margin >= 0 && margin <= 8 && inner == outer.adjusted(margin, margin, -margin, -margin);
}

struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    Fixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new Editor; }); }
    ~Fixture() { workspace.reset(); }
    WindowId window(WindowKind kind = WindowKind::Workbench, WindowId owner = {})
    {
        return manager->createWindow(kind, {QStringLiteral("Focus"), QSize(900, 640)}, owner);
    }
    QQuickWindow* view(WindowId id) const { return workspace->window(id); }
    bool show(WindowId id) const
    {
        QQuickWindow* shownWindow = nullptr;
        if (!QTest::qWaitFor([&] { return (shownWindow = view(id)); })) return false;
        shownWindow->requestActivate();
        return QTest::qWaitForWindowActive(shownWindow);
    }
    quick::DockSurfaceItem* dock(WindowId id) const
    {
        auto* shownWindow = view(id);
        return shownWindow ? shownWindow->contentItem()->findChild<quick::DockSurfaceItem*>() : nullptr;
    }
    PaneId pane(TabId tab) const { return manager->model().tab(tab)->activePane; }
    QQuickItem* content(TabId tab) const { return workspace->content(pane(tab)); }
    quick::RailButtonItem* railButton(WindowId id, TabId tab) const
    {
        for (auto* button : view(id)->contentItem()->findChildren<quick::RailButtonItem*>())
            if (button->tab() == tab && shown(button)) return button;
        return nullptr;
    }
};

void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

} // namespace

class FocusModeTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { settle(); }

    void groupScopeShowsOnlyItsGroupWithTheSameContent_data()
    {
        QTest::addColumn<int>("location"); QTest::addColumn<int>("edge");
        QTest::newRow("central") << int(GroupLocation::Central) << int(Edge::Left);
        for (const auto location : {GroupLocation::Pinned, GroupLocation::AutoHide})
            for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(location == GroupLocation::Pinned ? "pinned" : "autohide").arg(int(edge))))
                    << int(location) << int(edge);
    }
    // Group fullscreen shows the target group alone, central or from a
    // sidebar, filling the room inside the rails; the rails stay, and hide
    // and return with the sidebars. Hiding tab bars keeps a sidebar
    // group's header. The content stays the same item, and back in normal
    // the other groups return with the layout unchanged.
    void groupScopeShowsOnlyItsGroupWithTheSameContent()
    {
        QFETCH(int, location); QFETCH(int, edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto firstTab = manager.addTab(id, {QStringLiteral("first")});
        const auto targetTab = manager.addTab(id, {QStringLiteral("target")});
        const auto thirdTab = manager.addTab(id, {QStringLiteral("third")});
        QVERIFY(manager.moveTab(thirdTab, manager.model().groupForTab(firstTab), Placement::Bottom));
        if (GroupLocation(location) == GroupLocation::Central)
            QVERIFY(manager.moveTab(targetTab, manager.model().groupForTab(firstTab), Placement::Right));
        else
            QVERIFY(manager.moveTabToEdge(targetTab, Edge(edge), GroupLocation(location) == GroupLocation::Pinned));
        const auto railTab = manager.addTab(id, {QStringLiteral("rail")});
        QVERIFY(manager.moveTabToEdge(railTab, Edge::Bottom));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(targetTab));
        auto* dock = f.dock(id);
        QPointer<QQuickItem> first = f.content(firstTab), target = f.content(targetTab), third = f.content(thirdTab);
        QTRY_VERIFY(shown(target));
        const auto model = manager.model().toJson();
        const auto group = manager.model().groupForTab(targetTab);
        const auto railEdges = dock->edgeBarRects().keys();
        QVERIFY(manager.setViewMode(id, ViewMode::GroupFullscreen));
        QTRY_COMPARE(dock->groupRects().keys(), QList<GroupId>{group});
        QTRY_VERIFY(insetEqually(dock->groupRects().value(group), room(dock)));
        const auto scopedEdges = dock->edgeBarRects().keys();
        QCOMPARE(QSet<Edge>(scopedEdges.cbegin(), scopedEdges.cend()), QSet<Edge>(railEdges.cbegin(), railEdges.cend()));
        QCOMPARE(dock->tabBarRects().size(), 1);
        QVERIFY(shown(target)); QVERIFY(!shown(first)); QVERIFY(!shown(third));
        QCOMPARE(f.content(targetTab), target.data());
        QCOMPARE(manager.model().toJson(), model);
        QVERIFY(manager.setSideBarsVisible(id, false));
        QTRY_VERIFY(dock->edgeBarRects().isEmpty());
        QTRY_VERIFY(insetEqually(dock->groupRects().value(group), globalArea(dock)));
        QCOMPARE(manager.viewMode(id), ViewMode::GroupFullscreen);
        QVERIFY(manager.setSideBarsVisible(id, true));
        QTRY_VERIFY(insetEqually(dock->groupRects().value(group), room(dock)));
        QVERIFY(manager.setTabBarsVisible(id, false));
        QTRY_COMPARE(dock->tabBarRects().size(), GroupLocation(location) == GroupLocation::Central ? 0 : 1);
        QVERIFY(shown(target));
        QCOMPARE(manager.viewMode(id), ViewMode::GroupFullscreen);
        QVERIFY(manager.setTabBarsVisible(id, true));
        QTRY_COMPARE(dock->tabBarRects().size(), 1);
        QVERIFY(manager.setViewMode(id, ViewMode::Normal));
        QTRY_VERIFY(shown(first) && shown(third));
        if (GroupLocation(location) == GroupLocation::AutoHide) QVERIFY(manager.activateTab(targetTab));
        QTRY_VERIFY(shown(target));
        QCOMPARE(f.content(targetTab), target.data()); QCOMPARE(f.content(firstTab), first.data());
        QCOMPARE(manager.model().toJson(), model);
    }

    void paneScopeKeepsNestedSplitsAndBars_data()
    {
        QTest::addColumn<bool>("sharedTop"); QTest::addColumn<bool>("sharedBottom");
        for (const bool top : {false, true}) for (const bool bottom : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("top-%1-bottom-%2").arg(top ? "shared" : "per-pane", bottom ? "shared" : "per-pane")))
                << top << bottom;
    }
    // Pane fullscreen of one pane in a nested split shows that pane and its
    // bars, filling the page apart from shared bars; the other panes and
    // their bars hide. Hiding tab bars keeps the scope. Back in normal every
    // pane returns where it was, with its bars as their sharing says.
    void paneScopeKeepsNestedSplitsAndBars()
    {
        QFETCH(bool, sharedTop); QFETCH(bool, sharedBottom);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        TabOptions options{QStringLiteral("nested")};
        options.topBarSharing = sharedTop ? PaneBarSharing::Shared : PaneBarSharing::PerPane;
        options.bottomBarSharing = sharedBottom ? PaneBarSharing::Shared : PaneBarSharing::PerPane;
        const auto tab = manager.addTab(id, options);
        const auto firstPane = f.pane(tab);
        const auto targetPane = manager.splitPane(tab, firstPane, Placement::Right);
        const auto thirdPane = manager.splitPane(tab, firstPane, Placement::Bottom);
        QVERIFY(f.show(id));
        QTRY_VERIFY(f.workspace->content(thirdPane));
        QPointer<QQuickItem> first = f.workspace->content(firstPane), target = f.workspace->content(targetPane),
                             third = f.workspace->content(thirdPane);
        auto* firstTop = bar(); auto* targetTop = bar(); auto* firstBottom = bar(); auto* targetBottom = bar();
        QVERIFY(f.workspace->setPaneBar(firstPane, firstTop, true)); QVERIFY(f.workspace->setPaneBar(targetPane, targetTop, true));
        QVERIFY(f.workspace->setPaneBar(firstPane, firstBottom, false)); QVERIFY(f.workspace->setPaneBar(targetPane, targetBottom, false));
        QVERIFY(manager.focusPane(tab, targetPane));
        QTRY_VERIFY(shown(targetTop) && shown(targetBottom));
        auto* page = f.dock(id)->existingPage(tab); QVERIFY(page);
        QTRY_COMPARE(page->paneRects().size(), 3);
        const auto frames = page->paneRects();
        const auto model = manager.model().toJson();
        const auto topParent = targetTop->parentItem(), bottomParent = targetBottom->parentItem();
        QVERIFY(manager.setViewMode(id, ViewMode::PaneFullscreen));
        QTRY_VERIFY(shown(target) && !shown(first) && !shown(third));
        QCOMPARE(page->paneRects().keys(), QList<PaneId>{targetPane});
        QCOMPARE(targetTop->parentItem(), topParent); QCOMPARE(targetBottom->parentItem(), bottomParent);
        QVERIFY(shown(targetTop)); QVERIFY(shown(targetBottom));
        QVERIFY(!shown(firstTop)); QVERIFY(!shown(firstBottom));
        const auto targetFrame = page->paneRects().value(targetPane);
        QCOMPARE(targetFrame.width(), qRound(page->width()));
        QCOMPARE(targetFrame.height(), qRound(page->height()) - (sharedTop ? 22 : 0) - (sharedBottom ? 22 : 0));
        QCOMPARE(f.dock(id)->tabBarRects().size(), 1);
        QVERIFY(manager.setTabBarsVisible(id, false));
        QTRY_VERIFY(f.dock(id)->tabBarRects().isEmpty());
        QCOMPARE(manager.viewMode(id), ViewMode::PaneFullscreen); QVERIFY(shown(target));
        QVERIFY(manager.setTabBarsVisible(id, true));
        QVERIFY(manager.setViewMode(id, ViewMode::Normal));
        QTRY_VERIFY(shown(first) && shown(target) && shown(third));
        QTRY_COMPARE(page->paneRects(), frames);
        QCOMPARE(shown(firstTop), !sharedTop); QCOMPARE(shown(firstBottom), !sharedBottom);
        QVERIFY(shown(targetTop)); QVERIFY(shown(targetBottom));
        QCOMPARE(f.workspace->content(firstPane), first.data()); QCOMPARE(f.workspace->content(targetPane), target.data());
        QCOMPARE(f.workspace->content(thirdPane), third.data());
        QCOMPARE(manager.model().toJson(), model);
    }

    void zenHidesAndRestoresEveryContentBar_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("window") << int(ViewMode::WindowFullscreen);
        QTest::newRow("group") << int(ViewMode::GroupFullscreen);
        QTest::newRow("pane") << int(ViewMode::PaneFullscreen);
    }
    // In each fullscreen scope zen hides the tab's and both panes' bars and
    // the content takes their room; leaving zen shows the same bars again
    // where they were.
    void zenHidesAndRestoresEveryContentBar()
    {
        QFETCH(int, mode);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        TabOptions options{QStringLiteral("bars")};
        options.topBarSharing = options.bottomBarSharing = PaneBarSharing::PerPane;
        const auto tab = manager.addTab(id, options);
        const auto firstPane = f.pane(tab);
        const auto secondPane = manager.splitPane(tab, firstPane, Placement::Bottom);
        QVERIFY(f.show(id));
        QTRY_VERIFY(f.workspace->content(secondPane));
        QPointer<QQuickItem> first = f.workspace->content(firstPane), second = f.workspace->content(secondPane);
        const QList<QQuickItem*> bars{bar(), bar(), bar(), bar(), bar(), bar()};
        QVERIFY(f.workspace->setTabBar(tab, bars[0], true)); QVERIFY(f.workspace->setTabBar(tab, bars[1], false));
        QVERIFY(f.workspace->setPaneBar(firstPane, bars[2], true)); QVERIFY(f.workspace->setPaneBar(firstPane, bars[3], false));
        QVERIFY(f.workspace->setPaneBar(secondPane, bars[4], true)); QVERIFY(f.workspace->setPaneBar(secondPane, bars[5], false));
        QVERIFY(manager.focusPane(tab, firstPane));
        QVERIFY(manager.setViewMode(id, ViewMode(mode)));
        QTRY_VERIFY(shown(bars[2]) && shown(bars[3]));
        const auto model = manager.model().toJson();
        QList<bool> visibility; QList<QQuickItem*> parents;
        for (auto* item : bars) { visibility.append(shown(item)); parents.append(item->parentItem()); }
        QVERIFY(manager.setZenMode(id, true));
        QTRY_VERIFY(std::none_of(bars.cbegin(), bars.cend(), [](auto* item) { return shown(item); }));
        QTRY_COMPARE(globalArea(first), f.dock(id)->existingPage(tab)->paneRects().value(firstPane));
        QVERIFY(manager.setZenMode(id, false));
        for (int index = 0; index < bars.size(); ++index) {
            QTRY_COMPARE(shown(bars[index]), visibility[index]);
            QCOMPARE(bars[index]->parentItem(), parents[index]);
        }
        QCOMPARE(f.workspace->content(firstPane), first.data()); QCOMPARE(f.workspace->content(secondPane), second.data());
        QCOMPARE(manager.model().toJson(), model);
    }

    // Two windows keep their own scope and zen: one window's zen hides its
    // bar while the other enters and leaves pane fullscreen with its bar shown.
    void contentScopesAreIndependentAcrossWindows()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto firstWindow = f.window(), secondWindow = f.window();
        const auto firstTab = manager.addTab(firstWindow, {QStringLiteral("first")});
        const auto secondTab = manager.addTab(secondWindow, {QStringLiteral("second")});
        QVERIFY(f.show(firstWindow)); QVERIFY(f.show(secondWindow));
        QPointer<QQuickItem> first = f.content(firstTab), second = f.content(secondTab);
        auto* firstBar = bar(); auto* secondBar = bar();
        QVERIFY(f.workspace->setTabBar(firstTab, firstBar, true)); QVERIFY(f.workspace->setTabBar(secondTab, secondBar, true));
        QTRY_VERIFY(shown(firstBar) && shown(secondBar));
        QVERIFY(manager.activateTab(firstTab)); QVERIFY(manager.setViewMode(firstWindow, ViewMode::GroupFullscreen));
        QVERIFY(manager.setZenMode(firstWindow, true));
        QVERIFY(manager.activateTab(secondTab)); QVERIFY(manager.setViewMode(secondWindow, ViewMode::PaneFullscreen));
        QTRY_VERIFY(!shown(firstBar)); QTRY_VERIFY(shown(secondBar));
        QVERIFY(manager.setViewMode(secondWindow, ViewMode::Normal));
        QTRY_VERIFY(shown(secondBar)); QVERIFY(!shown(firstBar));
        QVERIFY(manager.setZenMode(firstWindow, false));
        QTRY_VERIFY(shown(firstBar)); QVERIFY(shown(secondBar));
        QCOMPARE(f.content(firstTab), first.data()); QCOMPARE(f.content(secondTab), second.data());
    }

    // Selecting another tab of the group keeps group fullscreen and shows
    // that tab's content in the one group.
    void groupScopeSurvivesSelectingAnotherTab()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto firstTab = manager.addTab(id, {QStringLiteral("first")});
        const auto secondTab = manager.addTab(id, {QStringLiteral("second")});
        const auto other = manager.addTab(id, {QStringLiteral("other")});
        QVERIFY(manager.moveTab(other, manager.model().groupForTab(firstTab), Placement::Right));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(firstTab));
        QVERIFY(manager.setViewMode(id, ViewMode::GroupFullscreen));
        QVERIFY(manager.activateTab(secondTab));
        QCOMPARE(manager.viewMode(id), ViewMode::GroupFullscreen);
        QTRY_VERIFY(shown(f.content(secondTab)));
        QTRY_VERIFY(!shown(f.content(other))); QVERIFY(!shown(f.content(firstTab)));
        QCOMPARE(f.dock(id)->groupRects().keys(), QList<GroupId>{manager.model().groupForTab(secondTab)});
    }

    // Pane fullscreen follows its pane to another tab of the window: the
    // same content shows, in that tab's group alone.
    void paneScopeFollowsSameWindowMovement()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto firstTab = manager.addTab(id, {QStringLiteral("source")});
        const auto pane = manager.splitPane(firstTab, f.pane(firstTab), Placement::Right);
        const auto secondTab = manager.addTab(id, {QStringLiteral("destination")});
        QVERIFY(manager.moveTab(secondTab, manager.model().groupForTab(firstTab), Placement::Bottom));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(firstTab)); QVERIFY(manager.focusPane(firstTab, pane));
        QTRY_VERIFY(f.workspace->content(pane));
        QPointer<QQuickItem> target = f.workspace->content(pane);
        QVERIFY(manager.setViewMode(id, ViewMode::PaneFullscreen));
        QVERIFY(manager.movePane(firstTab, pane, secondTab));
        QCOMPARE(manager.viewMode(id), ViewMode::PaneFullscreen);
        QCOMPARE(manager.windowViewState(id).pane, pane);
        QCOMPARE(manager.windowViewState(id).tab, secondTab);
        QCOMPARE(f.workspace->content(pane), target.data());
        QTRY_VERIFY(shown(target));
        QTRY_COMPARE(f.dock(id)->groupRects().keys(), QList<GroupId>{manager.model().groupForTab(secondTab)});
    }

    // Closing the scope's target leaves the scope and shows what remains.
    void closingTheTargetRestoresRemainingContent()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto remainingTab = manager.addTab(id, {QStringLiteral("remaining")});
        const auto targetTab = manager.addTab(id, {QStringLiteral("target")});
        QVERIFY(manager.moveTab(targetTab, manager.model().groupForTab(remainingTab), Placement::Right));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(targetTab));
        QVERIFY(manager.setViewMode(id, ViewMode::PaneFullscreen));
        QTRY_VERIFY(!shown(f.content(remainingTab)));
        QVERIFY(manager.closeTab(targetTab));
        QCOMPARE(manager.viewMode(id), ViewMode::Normal);
        QTRY_VERIFY(shown(f.content(remainingTab)));
        QCOMPARE(f.dock(id)->groupRects().size(), 1);
    }

    void clickingASidebarTabLeavesTheScope_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("group") << int(ViewMode::GroupFullscreen);
        QTest::newRow("pane") << int(ViewMode::PaneFullscreen);
    }
    // Clicking a sidebar tab outside a group or pane scope goes back to
    // window fullscreen and opens that tab's panel.
    void clickingASidebarTabLeavesTheScope()
    {
        QFETCH(int, mode);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto center = manager.addTab(id, {QStringLiteral("center")});
        const auto rail = manager.addTab(id, {QStringLiteral("rail")});
        QVERIFY(manager.moveTabToEdge(rail, Edge::Left));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(center)); QVERIFY(manager.setViewMode(id, ViewMode(mode)));
        quick::RailButtonItem* button = nullptr;
        QTRY_VERIFY((button = f.railButton(id, rail)));
        QTRY_VERIFY(f.dock(id)->groupRects().size() == 1);
        QTest::mouseClick(f.view(id), Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_COMPARE(manager.viewMode(id), ViewMode::WindowFullscreen);
        QTRY_VERIFY(shown(f.content(rail)));
        QCOMPARE(manager.model().groupForTab(rail), manager.context(id).group);
        QVERIFY(f.dock(id)->peek()); QCOMPARE(f.dock(id)->peekTab(), rail);
    }

    void hiddenHeadersKeepTheirPlace_data()
    {
        QTest::addColumn<int>("location"); QTest::addColumn<bool>("floating"); QTest::addColumn<int>("mode");
        for (const auto mode : {ViewMode::GroupFullscreen, ViewMode::PaneFullscreen}) {
            const auto suffix = mode == ViewMode::GroupFullscreen ? QStringLiteral("group") : QStringLiteral("pane");
            QTest::newRow(qPrintable("central-" + suffix)) << int(GroupLocation::Central) << false << int(mode);
            QTest::newRow(qPrintable("floating-" + suffix)) << int(GroupLocation::Central) << true << int(mode);
            QTest::newRow(qPrintable("pinned-" + suffix)) << int(GroupLocation::Pinned) << false << int(mode);
            QTest::newRow(qPrintable("autohide-" + suffix)) << int(GroupLocation::AutoHide) << false << int(mode);
        }
    }
    // With tab bars hidden, a pinned group keeps its header and an open
    // sidebar panel its title, in a normal window and in either scope; zen
    // hides every header, and leaving it brings back the same ones. The
    // content and layout stay.
    void hiddenHeadersKeepTheirPlace()
    {
        QFETCH(int, location); QFETCH(bool, floating); QFETCH(int, mode);
        Fixture f;
        auto& manager = *f.manager;
        const auto owner = f.window();
        manager.addTab(owner, {QStringLiteral("owner")});
        const auto id = floating ? f.window(WindowKind::Floating, owner) : owner;
        const auto tab = manager.addTab(id, {QStringLiteral("header policy")});
        if (GroupLocation(location) != GroupLocation::Central)
            QVERIFY(manager.moveTabToEdge(tab, Edge::Left, GroupLocation(location) == GroupLocation::Pinned));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(tab));
        QTRY_VERIFY(shown(f.content(tab)));
        QPointer<QQuickItem> content = f.content(tab);
        QVERIFY(manager.setTabBarsVisible(id, false));
        auto* dock = f.dock(id);
        const auto pinned = GroupLocation(location) == GroupLocation::Pinned ? 1 : 0;
        QTRY_COMPARE(dock->tabBarRects().size(), pinned);
        const auto peekTitled = [&] { return GroupLocation(location) != GroupLocation::AutoHide || (shown(dock->peek()) && dock->peek()->page()
            && dock->peek()->page()->y() > 1); };
        QVERIFY(peekTitled());
        const auto model = manager.model().toJson();
        QVERIFY(manager.setViewMode(id, ViewMode(mode)));
        QTRY_COMPARE(dock->tabBarRects().size(), GroupLocation(location) == GroupLocation::Central ? 0 : 1);
        QTRY_VERIFY(shown(content)); QVERIFY(!manager.tabBarsVisible(id));
        QVERIFY(manager.setZenMode(id, true));
        QTRY_VERIFY(dock->tabBarRects().isEmpty()); QVERIFY(shown(content));
        QVERIFY(manager.setZenMode(id, false));
        QTRY_COMPARE(dock->tabBarRects().size(), GroupLocation(location) == GroupLocation::Central ? 0 : 1);
        QVERIFY(!manager.tabBarsVisible(id));
        QVERIFY(manager.setViewMode(id, ViewMode::Normal));
        QTRY_COMPARE(dock->tabBarRects().size(), pinned);
        if (GroupLocation(location) == GroupLocation::AutoHide) QVERIFY(manager.activateTab(tab));
        QTRY_VERIFY(shown(content)); QVERIFY(peekTitled());
        QCOMPARE(f.content(tab), content.data());
        QCOMPARE(manager.model().toJson(), model);
    }

    void zenMovesTheFocusFromHiddenBarsToTheActiveContent_data()
    {
        QTest::addColumn<bool>("attached");
        QTest::newRow("tab-header") << false;
        QTest::newRow("attached-input") << true;
    }
    // Entering zen moves the focus out of the bars it hides. From a pinned
    // group's header it goes to the current central content, not to the
    // pinned one. A bar is part of its tab: focusing it makes that tab
    // current, and the focus goes to its content. The layout stays.
    void zenMovesTheFocusFromHiddenBarsToTheActiveContent()
    {
        QFETCH(bool, attached);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto tab = manager.addTab(id, {QStringLiteral("Central content")});
        const auto side = manager.addTab(id, {QStringLiteral("Pinned focus target")});
        QVERIFY(manager.moveTabToEdge(side, Edge::Left, true));
        QVERIFY(f.show(id));
        auto* navigation = bar();
        QVERIFY(f.workspace->setTabBar(side, navigation, true));
        QVERIFY(manager.activateTab(tab));
        QVERIFY(manager.setViewMode(id, ViewMode::WindowFullscreen));
        QQuickItem* focus = navigation;
        if (!attached) {
            QTRY_VERIFY(f.dock(id)->group(manager.model().groupForTab(side)));
            focus = f.dock(id)->group(manager.model().groupForTab(side))->tabBar();
        }
        QTRY_VERIFY(shown(focus));
        focus->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(focus->hasActiveFocus());
        const auto current = attached ? side : tab, other = attached ? tab : side;
        QTRY_COMPARE(manager.context(id).tab, current);
        const auto before = manager.model().toJson();
        QVERIFY(manager.setZenMode(id, true));
        QTRY_VERIFY(f.content(current)->hasActiveFocus());
        QVERIFY(!f.content(other)->hasActiveFocus());
        QCOMPARE(manager.model().toJson(), before);
        QCOMPARE(manager.context(id).tab, current);
        QVERIFY(manager.setZenMode(id, false));
        QCOMPARE(manager.model().toJson(), before);
        QCOMPARE(manager.context(id).tab, current);
    }

    // Zen in a window that is not active leaves the other window's focus
    // alone, even with the window's own focus in a header that zen hides;
    // activating the window again gives its central content the focus.
    void inactiveWindowKeepsItsContentFocusWithoutStealingTheOtherWindow()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto first = f.window();
        const auto tab = manager.addTab(first, {QStringLiteral("First")});
        const auto side = manager.addTab(first, {QStringLiteral("Pinned")});
        QVERIFY(manager.moveTabToEdge(side, Edge::Left, true));
        QVERIFY(manager.activateTab(tab));
        QVERIFY(f.show(first));
        QVERIFY(manager.setViewMode(first, ViewMode::WindowFullscreen));
        QTRY_VERIFY(f.view(first)->windowStates() & Qt::WindowFullScreen);
        QTRY_VERIFY(f.dock(first)->group(manager.model().groupForTab(side)));
        auto* header = f.dock(first)->group(manager.model().groupForTab(side))->tabBar();
        header->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(header->hasActiveFocus());
        QCOMPARE(manager.context(first).tab, tab);
        // A window opened now comes to the front over the full screen one.
        const auto second = f.window();
        const auto otherTab = manager.addTab(second, {QStringLiteral("Second")});
        QVERIFY(f.show(second));
        QVERIFY(manager.focusPane(otherTab, f.pane(otherTab)));
        QTRY_VERIFY(f.content(otherTab)->hasActiveFocus());
        const auto before = manager.model().toJson();
        QVERIFY(manager.setZenMode(first, true));
        settle();
        QCOMPARE(QGuiApplication::focusWindow(), f.view(second));
        QVERIFY(f.content(otherTab)->hasActiveFocus());
        QCOMPARE(manager.model().toJson(), before);
        QVERIFY(f.show(first));
        QTRY_VERIFY(f.content(tab)->hasActiveFocus());
        QCOMPARE(manager.model().toJson(), before);
        QCOMPARE(manager.context(first).tab, tab);
    }

    void sidebarPanelFollowsChangesMadeWhileItOpens_data()
    {
        QTest::addColumn<QString>("change");
        for (const auto* change : {"move-target", "pin-target", "close-target", "destroy-manager", "open-other-tab", "cancel-panel"})
            QTest::newRow(change) << QString::fromLatin1(change);
    }
    // Opening a sidebar tab notifies the host, which can change the layout
    // right there. The opening then follows the newest state: a moved or
    // pinned tab shows where it went, a closed one or a deleted workspace
    // leaves nothing, and a panel the host opened or closed stays so.
    void sidebarPanelFollowsChangesMadeWhileItOpens()
    {
        QFETCH(QString, change);
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        const auto keeper = manager.addTab(id, {QStringLiteral("Keeper")});
        const auto tab = manager.addTab(id, {QStringLiteral("Target")});
        QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
        const auto group = manager.model().groupForTab(tab);
        const auto pane = f.pane(tab);
        const auto other = manager.addTab(id, {QStringLiteral("Other")});
        QVERIFY(manager.moveTabToEdge(other, Edge::Right));
        const auto otherGroup = manager.model().groupForTab(other);
        QVERIFY(manager.activateTab(keeper));
        QVERIFY(f.show(id));
        QTRY_VERIFY(f.content(tab) && f.content(other));
        QVERIFY(!f.dock(id)->peek());
        QPointer<QQuickItem> content = f.content(tab), otherContent = f.content(other);
        QPointer<WindowManager> owner(f.manager.get());
        QPointer<QQuickWindow> window(f.view(id));
        QPointer<quick::DockSurfaceItem> dock(f.dock(id));
        bool notified = false, changed = false;
        connect(f.manager.get(), &WindowManager::layoutChanged, this, [&] {
            if (notified) return;
            notified = true;
            if (change == "move-target") changed = f.manager->moveTabToEdge(tab, Edge::Top);
            else if (change == "pin-target") changed = f.manager->pinTab(tab, true);
            else if (change == "close-target") changed = f.manager->closeTab(tab);
            else if (change == "destroy-manager") { f.workspace.reset(); f.manager.reset(); changed = true; }
            else if (change == "open-other-tab") { dock->showPeek(otherGroup, other); changed = true; }
            else { dock->closePeek(); changed = true; }
        });
        bool activated = false;
        if (change == "open-other-tab" || change == "cancel-panel") dock->showPeek(group, tab);
        else activated = manager.activateTab(tab);
        QVERIFY(notified); QVERIFY(changed);
        if (change == "destroy-manager") {
            QVERIFY(!activated); QVERIFY(!owner); QVERIFY(!window); QVERIFY(!dock);
            settle(); QVERIFY(!content);
            return;
        }
        QVERIFY(owner); QVERIFY(window); QVERIFY(dock);
        if (change == "close-target") {
            QVERIFY(!activated); QVERIFY(!manager.model().tab(tab));
            QVERIFY(!shown(dock->peek()));
            settle(); QVERIFY(!content);
        } else if (change == "open-other-tab") {
            QCOMPARE(dock->peekTab(), other);
            QTRY_VERIFY(shown(otherContent)); QVERIFY(!shown(content));
            QCOMPARE(manager.context(id).tab, other);
            QCOMPARE(f.workspace->content(pane), content.data());
        } else {
            QCOMPARE(f.workspace->content(pane), content.data());
            if (change == "pin-target") {
                QVERIFY(activated);
                QCOMPARE(manager.model().group(manager.model().groupForTab(tab))->location, GroupLocation::Pinned);
                QVERIFY(!shown(dock->peek()));
                QTRY_VERIFY(shown(content));
            } else if (change == "move-target") {
                QVERIFY(activated);
                QCOMPARE(manager.model().group(manager.model().groupForTab(tab))->edge, Edge::Top);
                // The left request went with the move; opening it again
                // opens the top panel.
                QVERIFY(manager.activateTab(tab));
                QTRY_COMPARE(dock->peekTab(), tab);
                QTRY_VERIFY(shown(content));
                QVERIFY(dock->peek()->y() < dock->height() / 2 && dock->peek()->width() > dock->peek()->height());
            } else {
                QVERIFY(!shown(dock->peek())); QVERIFY(!shown(content));
            }
        }
        QVERIFY(manager.model().validate());
    }

    // Closing the old panel parks its page; if the host opens another panel
    // from that change, the newer panel wins over the one being replaced.
    void closingAnExistingPanelKeepsTheNewerRequest()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto id = f.window();
        manager.addTab(id, {QStringLiteral("Keeper")});
        const auto firstTab = manager.addTab(id, {QStringLiteral("First panel")});
        QVERIFY(manager.moveTabToEdge(firstTab, Edge::Left));
        const auto newerTab = manager.addTab(id, {QStringLiteral("Newer panel")});
        QVERIFY(manager.moveTabToEdge(newerTab, Edge::Right));
        QVERIFY(f.show(id));
        QVERIFY(manager.activateTab(firstTab));
        auto* dock = f.dock(id);
        QTRY_COMPARE(dock->peekTab(), firstTab);
        QTRY_VERIFY(shown(f.content(firstTab)));
        QPointer<QQuickItem> first = f.content(firstTab);
        QTRY_VERIFY(f.content(newerTab));
        QPointer<QQuickItem> newer = f.content(newerTab);
        QPointer<quick::TabContentItem> firstPage = dock->existingPage(firstTab); QVERIFY(firstPage);
        QPointer<QQuickItem> panel = dock->peek();
        const auto firstGroup = manager.model().groupForTab(firstTab);
        const auto newerGroup = manager.model().groupForTab(newerTab);
        bool reopened = false;
        connect(firstPage.data(), &QQuickItem::parentChanged, this, [&] {
            // The old panel parks the page: the host opens another one.
            if (reopened || firstPage->parentItem()) return;
            reopened = true;
            dock->showPeek(newerGroup, newerTab);
        });
        dock->showPeek(firstGroup, firstTab);
        QVERIFY(reopened); QVERIFY(firstPage); QVERIFY(!panel);
        QCOMPARE(dock->peekTab(), newerTab);
        QCOMPARE(dock->findChildren<quick::PeekItem*>().size(), 1);
        QTRY_VERIFY(shown(newer)); QVERIFY(!shown(first));
        QCOMPARE(manager.context(id).tab, newerTab);
        QCOMPARE(f.content(firstTab), first.data()); QCOMPARE(f.content(newerTab), newer.data());
        QVERIFY(manager.model().validate());
    }
};

QTEST_MAIN(FocusModeTest)
#include "focus_mode_test.moc"
