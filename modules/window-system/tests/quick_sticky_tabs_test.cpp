// SPDX-License-Identifier: MIT
// Sticky tabs in a Quick strip (tab strip design 5): compact and shrunk
// sticky tabs share one narrower width, stay at the viewport's start while
// the other tabs scroll in a single row, and take their own row when asked.
// Exact widths, colors and the compact tile's icon are appearance and are
// not checked here. Dimensions: sizing x single/separate row x one/several
// rows.
#include "quick/dock_surface_item.hpp"
#include "quick/button_item.hpp"
#include "quick/group_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "style/tab_label_geometry.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QQuickWindow>
#include <QTest>

using namespace window_system;
using namespace window_system::quick;

namespace {
// Lets the workspace's queued sync and the strip's layout run.
void settle()
{
    for (int round = 0; round < 3; ++round) { QCoreApplication::processEvents(); QTest::qWait(10); }
}

TabAppearance sized(StickyTabSizing sizing)
{
    TabAppearance appearance;
    appearance.showIcons = false; appearance.showNewTabButton = false; appearance.stickySizing = sizing;
    return appearance;
}

// One window with one group of `count` tabs, the first `sticky` of them
// sticky.
struct Strip {
    Strip(const TabAppearance& appearance, QSize size, int count, int sticky)
    {
        manager.setTabAppearance(appearance);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Sticky"), size});
        for (int index = 0; index < count; ++index)
            tabs << manager.addTab(window, {QStringLiteral("Wide title %1").arg(index + 1), QStringLiteral("label"), {}});
        for (int index = 0; index < sticky; ++index) manager.setTabSticky(tabs[index], true);
        groupId = manager.model().groupForTab(tabs[0]);
    }
    bool show()
    {
        if (!QTest::qWaitFor([&] { return workspace.window(window); })) return false;
        view = workspace.window(window);
        view->requestActivate();
        if (!QTest::qWaitForWindowActive(view)) return false;
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>();
        if (!dock || !QTest::qWaitFor([&] { return dock->group(groupId) && dock->group(groupId)->count() == tabs.size(); })) return false;
        group = dock->group(groupId);
        group->tabBar()->setSmoothScrolling(false);
        settle();
        return !strip().tabRect(strip().currentIndex()).isEmpty();
    }
    const TabStripController& strip() const { return group->tabBar()->controller(); }
    int index(TabId tab) const { return int(manager.model().group(groupId)->tabs.indexOf(tab)); }
    QPoint scene(QPoint local) const { return group->tabBar()->mapToScene(QPointF(local)).toPoint(); }
    QPoint global(QPoint local) const { return group->tabBar()->mapToGlobal(QPointF(local)).toPoint(); }
    void click(QPoint local) const { QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, scene(local)); }
    bool scroll(QPoint local, int delta) const { return group->tabBar()->scrollAt(local, {0, delta}, false); }
    TabId active() const { return manager.model().group(groupId)->activeTab; }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId window;
    GroupId groupId;
    QVector<TabId> tabs;
    QQuickWindow* view = nullptr;
    GroupItem* group = nullptr;
};
} // namespace

class QuickStickyTabsTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // Compact and shrunk sticky tabs share one width, narrower than their
    // natural one; normal ones keep theirs. The other tabs follow without
    // a gap at their natural width, and an unstuck tab gets its own back.
    // A press at a compact tile's trailing end selects it: it has no
    // unstick action there.
    void sizedStickyTabsShareTheirWidth_data()
    {
        QTest::addColumn<StickyTabSizing>("sizing");
        QTest::newRow("normal") << StickyTabSizing::Normal;
        QTest::newRow("compact") << StickyTabSizing::Compact;
        QTest::newRow("shrink") << StickyTabSizing::Shrink;
    }
    void sizedStickyTabsShareTheirWidth()
    {
        QFETCH(StickyTabSizing, sizing);
        Strip s(sized(sizing), {900, 240}, 4, 2);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int width = strip.tabRect(0).width();
        if (sizing == StickyTabSizing::Normal) QVERIFY(width >= strip.naturalTabWidth(0));
        else { QVERIFY(width < strip.naturalTabWidth(0)); QCOMPARE(strip.tabRect(1).width(), width); }
        QCOMPARE(strip.tabRect(1).left(), strip.tabRect(0).right() + 1);
        QCOMPARE(strip.tabRect(2).width(), strip.naturalTabWidth(2));
        QCOMPARE(strip.tabRect(2).left(), strip.tabRect(1).right() + 1);
        if (sizing == StickyTabSizing::Compact) {
            QVERIFY(s.manager.activateTab(s.tabs[2])); settle();
            s.click({strip.tabRect(0).right() - 4, strip.tabRect(0).center().y()});
            QTRY_COMPARE(s.active(), s.tabs[0]);
            QVERIFY(s.manager.isTabSticky(s.tabs[0]));
        }
        QVERIFY(s.manager.setTabSticky(s.tabs[1], false));
        QTRY_COMPARE(s.strip().stickyCount(), 1);
        QCOMPARE(s.index(s.tabs[1]), 1);
        QCOMPARE(strip.tabRect(1).width(), strip.naturalTabWidth(1));
    }

    // Shrunk sticky titles have a limit of their own: the regular clipping
    // changes the other tabs and leaves the sticky ones alone. A tab carried
    // among the sticky tabs is as wide as they are. A limit above the title
    // shows the whole title with no space after it.
    void shrunkStickyTitlesUseTheirOwnLimit()
    {
        auto appearance = sized(StickyTabSizing::Shrink); appearance.shrinkStickyTitleWidth = 20;
        appearance.clipTitles = true; appearance.maximumTitleWidth = 10;
        Strip s(appearance, {900, 240}, 4, 2);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int sticky = strip.tabRect(0).width(), clipped = strip.tabRect(2).width();
        QCOMPARE(strip.tabRect(1).width(), sticky);
        QCOMPARE(strip.frozenExtent(), 2 * sticky);
        // The first limit is under a tab's least width; this one shows more
        // of the title.
        appearance.maximumTitleWidth = 60; QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_VERIFY(strip.tabRect(2).width() > clipped);
        QCOMPARE(strip.tabRect(0).width(), sticky);

        const QPoint gap(strip.tabRect(1).left() + 2, strip.tabRect(1).center().y());
        QCOMPARE(s.group->insertionIndex(s.global(gap), TabLayoutInput::Carried::Tab), 1);
        s.group->setInsertionPreview(1, {{QStringLiteral("A carried tab with a long title"), false}}, true, TabLayoutInput::Carried::Tab);
        QVERIFY(s.group->insertionSticky());
        QCOMPARE(strip.dropPreviewRect().width(), sticky);
        s.group->setInsertionPreview(-1, {}, false, TabLayoutInput::Carried::Tab);

        appearance.clipTitles = false; appearance.stickySizing = StickyTabSizing::Normal;
        QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_VERIFY(strip.tabRect(0).width() > sticky);
        const int whole = strip.tabRect(0).width();
        appearance.stickySizing = StickyTabSizing::Shrink; appearance.shrinkStickyTitleWidth = 300;
        QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_COMPARE(strip.tabRect(0).width(), whole);
        QCOMPARE(strip.tabRect(1).left(), strip.tabRect(0).right() + 1);
        QCOMPARE(strip.tabRect(2).left(), strip.tabRect(1).right() + 1);
    }

    // In one row, compact and shrunk sticky tabs stay at the viewport's
    // start while the others scroll beneath them. A click over them selects
    // the sticky tab, and a drop over them goes among them. Normal sticky
    // tabs scroll away, and with several rows nothing stays in view.
    void sizedStickyTabsStayInViewWhileOthersScroll_data()
    {
        QTest::addColumn<StickyTabSizing>("sizing"); QTest::addColumn<bool>("frozen");
        QTest::newRow("compact") << StickyTabSizing::Compact << true;
        QTest::newRow("shrink") << StickyTabSizing::Shrink << true;
        QTest::newRow("normal") << StickyTabSizing::Normal << false;
    }
    void sizedStickyTabsStayInViewWhileOthersScroll()
    {
        QFETCH(StickyTabSizing, sizing); QFETCH(bool, frozen);
        Strip s(sized(sizing), {500, 240}, 20, 2);
        QVERIFY(s.show());
        QVERIFY(s.manager.activateTab(s.tabs[0]));
        const auto& strip = s.strip();
        QTRY_VERIFY(!strip.tabRect(0).isEmpty());
        const int width = strip.tabRect(0).width();
        QCOMPARE(strip.frozenExtent(), frozen ? 2 * width : 0);
        const int y = strip.tabRect(0).center().y();
        QVERIFY(s.scroll({strip.scrollViewport().right() - 10, y}, -600));
        QTRY_VERIFY(strip.scrollOffset() > 3 * width);
        if (!frozen) { QTRY_VERIFY(strip.tabRect(0).isEmpty()); return; }
        const int start = strip.scrollViewport().left();
        QCOMPARE(strip.tabRect(0).left(), start);
        QCOMPARE(strip.tabRect(1).left(), start + width);
        QVERIFY(s.manager.activateTab(s.tabs[1])); settle();
        const int offset = strip.scrollOffset();
        s.click({start + 10, y});
        QTRY_COMPARE(s.active(), s.tabs[0]);
        QCOMPARE(strip.scrollOffset(), offset);
        QCOMPARE(s.group->insertionIndex(s.global({start + 3, y}), TabLayoutInput::Carried::Tab), 0);
        QCOMPARE(s.group->insertionIndex(s.global({start + 2 * width - 3, y}), TabLayoutInput::Carried::Tab), 2);
        QVERIFY(s.group->insertionIndex(s.global({start + 2 * width + 3, y}), TabLayoutInput::Carried::Tab) > 2);
    }

    void multilineStickyTabsAreNotFrozen()
    {
        auto appearance = sized(StickyTabSizing::Compact); appearance.multiline = appearance.stickyMultiline = true;
        Strip s(appearance, {500, 300}, 20, 2);
        QVERIFY(s.show());
        QCOMPARE(s.strip().frozenExtent(), 0);
    }

    // A tab scrolled under the sticky tabs comes out from under them when it
    // is activated and stops clear of the fade after them (tab strip design
    // 3.5). Activating a sticky tab never scrolls.
    void activatingAScrolledTabRevealsItPastTheStickyTabs()
    {
        Strip s(sized(StickyTabSizing::Shrink), {500, 240}, 20, 2);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int runEnd = strip.scrollViewport().left() + strip.frozenExtent();
        QVERIFY(s.manager.activateTab(s.tabs[19]));
        QTRY_VERIFY(strip.scrollOffset() > 0);
        int hidden = -1;
        for (int index = 2; index < strip.count(); ++index)
            if (strip.contentTabRect(index).left() - strip.scrollOffset() < runEnd) hidden = index;
        QVERIFY(hidden >= 2);
        QVERIFY(s.manager.activateTab(s.tabs[hidden]));
        QTRY_COMPARE(strip.tabRect(hidden).left(), runEnd + strip.metrics().edgeFade);
        QCOMPARE(strip.tabRect(hidden).width(), strip.contentTabRect(hidden).width());
        const int offset = strip.scrollOffset();
        QVERIFY(s.manager.activateTab(s.tabs[1])); settle();
        QCOMPARE(strip.scrollOffset(), offset);
    }

    // On a row of their own the sticky tabs sit above the others, with the
    // list button ending that row. The other row scrolls under none of
    // them, each row takes its own drops, and right after the sticky tabs
    // is a sticky drop. Without sticky tabs the strip has one row.
    void aSeparateStickyRowHoldsItsOwnTabsAndDrops()
    {
        auto appearance = sized(StickyTabSizing::Normal); appearance.stickyTabsOnSeparateRow = true;
        Strip s(appearance, {600, 240}, 12, 3);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int row = strip.metrics().rowHeight, top = strip.tabRect(0).top();
        for (int index = 0; index < 3; ++index) QCOMPARE(strip.tabRect(index).top(), top);
        for (int index = 3; index < 12; ++index)
            if (!strip.tabRect(index).isEmpty()) QCOMPARE(strip.tabRect(index).top(), top + row);
        QCOMPARE(strip.tabRect(3).left(), strip.tabRect(0).left());
        auto* list = s.group->findChild<ButtonItem*>("TabListButton"); QVERIFY(list && list->isVisible());
        const int listCenter = int(list->mapToItem(s.group->tabBar(), list->boundingRect().center()).y());
        QVERIFY(listCenter >= top && listCenter < top + row);
        QCOMPARE(strip.frozenExtent(), 0);
        QVERIFY(s.scroll({strip.scrollViewport().center().x(), top + row + row / 2}, -600));
        QTRY_VERIFY(strip.scrollOffset() > 0);
        QCOMPARE(strip.tabRect(0).left(), strip.scrollViewport().left());
        QCOMPARE(strip.tabRect(1).left(), strip.tabRect(0).right() + 1);
        QTRY_VERIFY(strip.tabRect(3).isEmpty());
        const int y = strip.tabRect(0).center().y();
        const auto end = strip.insertionAt({strip.tabRect(2).right() + 4, y});
        QVERIFY(end.sticky); QCOMPARE(end.index, 3);
        const auto other = strip.insertionAt({strip.scrollViewport().left() + 2, y + row});
        QVERIFY(!other.sticky); QVERIFY(other.index >= 3);
        QCOMPARE(strip.insertionAt({strip.scrollViewport().left() + 2, y}).index, 0);
        const qreal twoRows = s.group->tabBar()->height();
        for (int index = 0; index < 3; ++index) QVERIFY(s.manager.setTabSticky(s.tabs[index], false));
        QTRY_COMPARE(s.group->tabBar()->height(), twoRows - row);
    }

    // In a narrow strip, a single sticky row scrolls on its own and leaves
    // the other row's position; with several rows the sticky tabs wrap on
    // rows of their own, and compact ones fit on one.
    void aSeparateStickyRowScrollsOrWrapsOnItsOwn()
    {
        auto appearance = sized(StickyTabSizing::Normal); appearance.stickyTabsOnSeparateRow = true;
        Strip s(appearance, {260, 240}, 6, 3);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int row = strip.metrics().rowHeight;
        QCOMPARE(strip.contentTabRect(2).top(), strip.contentTabRect(0).top());
        QCOMPARE(strip.contentTabRect(3).top(), strip.contentTabRect(0).top() + row);
        QVERIFY(strip.isOverflowing());
        const int regular = strip.scrollOffset();
        QVERIFY(s.scroll(strip.tabRect(0).center(), -120));
        QCOMPARE(strip.scrollOffset(), regular);
        QVERIFY(strip.stickyScrollOffset() > 0);
        appearance.multiline = appearance.stickyMultiline = true; QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_VERIFY(strip.contentTabRect(2).top() > strip.contentTabRect(0).top());
        QVERIFY(strip.contentTabRect(3).top() > strip.contentTabRect(2).top());
        appearance.stickySizing = StickyTabSizing::Compact; QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_COMPARE(strip.contentTabRect(2).top(), strip.contentTabRect(0).top());
        QCOMPARE(strip.contentTabRect(3).top(), strip.contentTabRect(0).top() + row);
    }

    // Full sticky rows wrap within the viewport and the new-tab buttons
    // follow the few other tabs on the next row: nothing overflows.
    void fullStickyRowsDoNotMakeTheStripScroll()
    {
        auto appearance = sized(StickyTabSizing::Shrink); appearance.stickyTabsOnSeparateRow = true;
        appearance.showNewTabButton = true; appearance.multiline = appearance.stickyMultiline = true;
        Strip s(appearance, {8 * tabBarTabWidth({0, 0, defaultShrinkStickyTitleWidth}) + 40, 500}, 14, 12);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QVERIFY(strip.tabRect(11).top() > strip.tabRect(0).top());
        QCOMPARE(strip.tabRect(12).top(), strip.tabRect(11).top() + strip.metrics().rowHeight);
        QCOMPARE(strip.tabRect(12).left(), strip.tabRect(0).left());
        auto* create = s.group->findChild<ButtonItem*>("NewTabButton"); QVERIFY(create && create->isVisible());
        const int createCenter = int(create->mapToItem(s.group->tabBar(), create->boundingRect().center()).y());
        QVERIFY(createCenter >= strip.tabRect(13).top() && createCenter <= strip.tabRect(13).bottom());
        QVERIFY(!strip.isOverflowing());
    }

    // Collapsed rows show the sticky row and the active tab's row; choosing
    // a sticky tab keeps that row. Expanding shows every row, sticky first.
    void collapsedRowsKeepTheStickyRowShown()
    {
        auto appearance = sized(StickyTabSizing::Normal); appearance.stickyTabsOnSeparateRow = true;
        appearance.multiline = appearance.stickyMultiline = true;
        appearance.showAllRows = appearance.stickyShowAllRows = false;
        appearance.rowExpansion = TabRowExpansion::Push; appearance.wheelExpandRows = true;
        Strip s(appearance, {500, 300}, 20, 2);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int row = strip.metrics().rowHeight, top = strip.tabRect(0).top();
        QVERIFY(s.manager.activateTab(s.tabs[17]));
        QTRY_COMPARE(strip.tabRect(17).top(), top + row);
        QVERIFY(strip.tabRect(2).isEmpty() || strip.tabRect(2).top() == top + row);
        QVERIFY(strip.hiddenTabs() > 0);
        QVERIFY(s.manager.activateTab(s.tabs[1])); settle();
        QCOMPARE(strip.tabRect(17).top(), top + row);
        QVERIFY(s.scroll(strip.tabRect(1).center(), -120));
        QTRY_VERIFY(strip.expanded());
        QCOMPARE(strip.hiddenTabs(), 0);
        QCOMPARE(strip.tabRect(1).top(), top); QCOMPARE(strip.tabRect(2).top(), top + row);
    }
};

QTEST_MAIN(QuickStickyTabsTest)
#include "quick_sticky_tabs_test.moc"
