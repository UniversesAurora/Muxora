// SPDX-License-Identifier: MIT
// Sticky tabs in a Quick strip (tab strip design 5): compact and shrunk
// sticky tabs stay at the viewport's start while the other tabs scroll in a
// single row, and take their own row when asked, under clicks, the wheel and
// drops. Their layout is in sticky-tab-strip; exact widths, colors and the
// compact tile's icon are appearance and are not checked here.
#include "quick_settle.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/button_item.hpp"
#include "quick/group_item.hpp"
#include "quick/tab_bar_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
using namespace window_system::quick;
using quick_settle::settle;

namespace {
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

    WindowManager manager;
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

    void aPressAtACompactTilesEndSelectsIt()
    {
        Strip s(sized(StickyTabSizing::Compact), {900, 240}, 4, 2);
        QVERIFY(s.show());
        QVERIFY(s.manager.activateTab(s.tabs[2])); settle();
        const auto tile = s.strip().tabRect(0);
        s.click({tile.right() - 4, tile.center().y()});
        QTRY_COMPARE(s.active(), s.tabs[0]);
        QVERIFY(s.manager.isTabSticky(s.tabs[0]));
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
        auto appearance = sized(sizing); appearance.multiline = appearance.stickyMultiline = true;
        QVERIFY(s.manager.setTabAppearance(appearance));
        QTRY_COMPARE(strip.frozenExtent(), 0);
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
};

WINDOW_SYSTEM_TEST_MAIN(QuickStickyTabsTest, "quick-sticky-tabs", Gui)
#include "quick_sticky_tabs_test.moc"
