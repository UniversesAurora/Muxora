// SPDX-License-Identifier: MIT
// Sticky tabs in the strip's own layout (tab strip design 5): the width they
// share, their rows when they have some of their own, and a carried sticky
// tile. What needs a window is in quick-sticky-tabs.
#include "docking/tab_group_controller.hpp"
#include "tab_strip_harness.hpp"
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>

using namespace window_system;

namespace {
TabAppearance sized(StickyTabSizing sizing)
{
    TabAppearance appearance;
    appearance.showIcons = false; appearance.stickySizing = sizing;
    return appearance;
}

// `count` tabs, the first `sticky` of them sticky.
struct Strip {
    Strip(const TabAppearance& appearance, int count, int sticky, TabBarPlacement placement = TabBarPlacement::Top)
    {
        bar.setAppearance(appearance, placement);
        for (int index = 0; index < count; ++index)
            bar.setTabData(bar.addTab({}, QStringLiteral("Wide title %1").arg(index + 1)), QUuid::createUuid());
        bar.setStickyCount(sticky);
    }
    void setSize(QSize size) { bar.setAvailableSize(size); resize(bar, size); }

    TabStripController bar{defaultTheme(), stripEnvironment()};
};

constexpr auto oneTab = TabLayoutInput::Carried::Tab;
} // namespace

class StickyTabStripTest final : public QObject {
    Q_OBJECT
private slots:
    // Compact and shrunk sticky tabs share one width, narrower than their
    // natural one; normal ones keep theirs. The other tabs follow without
    // a gap at their natural width, and an unstuck tab gets its own back.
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
        auto appearance = sized(sizing);
        appearance.shrinkStickyTitleWidth = 20; // Less than any title.
        Strip s(appearance, 4, 2);
        s.setSize({6 * s.bar.naturalTabWidth(0), 40});
        const int width = s.bar.tabRect(0).width();
        if (sizing == StickyTabSizing::Normal) QVERIFY(width >= s.bar.naturalTabWidth(0));
        else { QVERIFY(width < s.bar.naturalTabWidth(0)); QCOMPARE(s.bar.tabRect(1).width(), width); }
        QCOMPARE(s.bar.tabRect(1).left(), s.bar.tabRect(0).right() + 1);
        QCOMPARE(s.bar.tabRect(2).left(), s.bar.tabRect(1).right() + 1);
        QCOMPARE(s.bar.tabRect(2).width(), s.bar.naturalTabWidth(2));
        s.bar.setStickyCount(1);
        QCOMPARE(s.bar.tabRect(1).width(), s.bar.naturalTabWidth(1));
    }

    void crowdedSingleRowScrollsBothStickyAndRegularTabsIntoReach_data()
    {
        QTest::addColumn<StickyTabSizing>("sizing");
        QTest::addColumn<int>("remaining");
        QTest::newRow("compact-exact-fit") << StickyTabSizing::Compact << 0;
        QTest::newRow("compact-overflow") << StickyTabSizing::Compact << -1;
        QTest::newRow("shrink-exact-fit") << StickyTabSizing::Shrink << 0;
        QTest::newRow("shrink-no-room-to-read") << StickyTabSizing::Shrink << 1;
    }

    void crowdedSingleRowScrollsBothStickyAndRegularTabsIntoReach()
    {
        QFETCH(StickyTabSizing, sizing);
        QFETCH(int, remaining);
        const int sticky = 8, count = sticky + 2;
        Strip s(sized(sizing), count, sticky);
        s.setSize({count * s.bar.naturalTabWidth(0) * 2, 40});
        const int stickyWidth = s.bar.frozenExtent();
        QVERIFY(stickyWidth > 0);
        s.setSize({stickyWidth + remaining, 40});

        QVERIFY(s.bar.keyPress(Qt::Key_End));
        QCOMPARE(s.bar.currentIndex(), count - 1);
        const auto last = s.bar.tabRect(count - 1);
        QVERIFY(!last.isEmpty());
        QVERIFY(s.bar.fullyVisible(count - 1));
        QCOMPARE(s.bar.tabAt(last.center()), count - 1);
        const auto frame = s.bar.captureStripFrame();
        QCOMPARE(frame->lanes.size(), 1);
        const auto& lane = frame->lanes.first();
        QVERIFY(lane.regularClip.contains(last.center()));
        const auto id = s.bar.tabData(count - 1).toUuid();
        QVERIFY(std::ranges::any_of(lane.regular, [id](const TabStripLabelSample& label) { return label.id == id; }));
        QVERIFY(s.bar.tabRect(0).isEmpty());

        QVERIFY(s.bar.keyPress(Qt::Key_Home));
        const auto first = s.bar.tabRect(0);
        QVERIFY(!first.isEmpty());
        QCOMPARE(s.bar.tabAt(first.center()), 0);
    }

    // In a narrow strip, a single sticky row scrolls on its own and leaves
    // the other row's position; with several rows the sticky tabs wrap on
    // rows of their own, and compact ones fit on one.
    void aSeparateStickyRowScrollsOrWrapsOnItsOwn()
    {
        auto appearance = sized(StickyTabSizing::Normal); appearance.stickyTabsOnSeparateRow = true;
        Strip s(appearance, 6, 3);
        const auto& bar = s.bar;
        s.setSize({2 * bar.tabExtent(0, true) + 20, 400});
        const int row = bar.metrics().rowHeight;
        QCOMPARE(bar.contentTabRect(2).top(), bar.contentTabRect(0).top());
        QCOMPARE(bar.contentTabRect(3).top(), bar.contentTabRect(0).top() + row);
        const int regular = bar.scrollOffset();
        QVERIFY(scrollAt(s.bar, bar.tabRect(0).center(), {0, -120}));
        QCOMPARE(bar.scrollOffset(), regular);
        QVERIFY(bar.stickyScrollOffset() > 0);
        appearance.multiline = appearance.stickyMultiline = true;
        s.bar.setAppearance(appearance, TabBarPlacement::Top);
        QVERIFY(bar.contentTabRect(2).top() > bar.contentTabRect(0).top());
        QVERIFY(bar.contentTabRect(3).top() > bar.contentTabRect(2).top());
        appearance.stickySizing = StickyTabSizing::Compact;
        s.bar.setAppearance(appearance, TabBarPlacement::Top);
        QCOMPARE(bar.contentTabRect(2).top(), bar.contentTabRect(0).top());
        QCOMPARE(bar.contentTabRect(3).top(), bar.contentTabRect(0).top() + row);
    }

    // Full sticky rows wrap within the viewport and the new-tab buttons
    // follow the few other tabs on the next row: nothing overflows.
    void fullStickyRowsDoNotMakeTheStripScroll()
    {
        auto appearance = sized(StickyTabSizing::Shrink); appearance.stickyTabsOnSeparateRow = true;
        appearance.multiline = appearance.stickyMultiline = true;
        Strip s(appearance, 14, 12);
        auto environment = s.bar.environment();
        environment.controls.trailingWidth = 50; environment.controls.trailingPresent = true;
        environment.controls.endWidth = 30; environment.controls.endPresent = true;
        s.bar.setEnvironment(environment);
        const auto& bar = s.bar;
        s.setSize({8 * bar.tabExtent(0, true) + 40, 500});
        QVERIFY(bar.tabRect(11).top() > bar.tabRect(0).top());
        QCOMPARE(bar.tabRect(12).top(), bar.tabRect(11).top() + bar.metrics().rowHeight);
        QCOMPARE(bar.tabRect(12).left(), bar.tabRect(0).left());
        QCOMPARE(bar.controlState().rects.trailing.top(), bar.tabRect(13).top());
        QVERIFY(!bar.isOverflowing());
    }

    // Collapsed rows show the sticky row and the active tab's row; choosing
    // a sticky tab keeps that row. Expanding shows every row, sticky first.
    void collapsedRowsKeepTheStickyRowShown()
    {
        auto appearance = sized(StickyTabSizing::Normal); appearance.stickyTabsOnSeparateRow = true;
        appearance.multiline = appearance.stickyMultiline = true;
        appearance.showAllRows = appearance.stickyShowAllRows = false;
        appearance.rowExpansion = TabRowExpansion::Push; appearance.wheelExpandRows = true;
        Strip s(appearance, 20, 2);
        const auto& bar = s.bar;
        s.setSize({5 * bar.tabExtent(0, true), 800});
        const int row = bar.metrics().rowHeight, top = bar.tabRect(0).top();
        s.bar.setCurrentIndex(17);
        QCOMPARE(bar.tabRect(17).top(), top + row);
        QVERIFY(bar.tabRect(2).isEmpty());
        QVERIFY(bar.hiddenTabs() > 0);
        s.bar.setCurrentIndex(1);
        QCOMPARE(bar.tabRect(17).top(), top + row);
        QVERIFY(scrollAt(s.bar, bar.tabRect(1).center(), {0, -120}));
        QVERIFY(bar.expanded());
        QCOMPARE(bar.hiddenTabs(), 0);
        QCOMPARE(bar.tabRect(1).top(), top); QCOMPARE(bar.tabRect(2).top(), top + row);
    }

    // In a column, a carried compact tile keeps its size, and the last one
    // stays sticky until the pointer reaches the visible divider below the
    // tiles.
    void aCarriedTileStaysStickyUntilTheVisibleDivider()
    {
        Strip s(sized(StickyTabSizing::Compact), 12, 12, TabBarPlacement::Left);
        const auto& bar = s.bar;
        s.setSize({220, 500});
        TabGroupController group(defaultTheme(), s.bar);
        // The first tile of the second row, alone there.
        const int last = bar.tabLayout().tileColumns;
        QVERIFY(last < 12);
        s.bar.setStickyCount(last + 1);
        QCOMPARE(bar.tabLayout().tileColumns, last);
        const auto original = bar.tabRect(last);
        const DragAnchor grab{original.center() - original.topLeft(), original.size()};
        const QVector<CarriedLabel> carried{{bar.tabText(last), false}};
        s.bar.setDraggedTab(bar.tabData(last).toUuid());
        group.setLiftedTab(original.center(), grab);
        group.setInsertionPreview(last, carried, true, oneTab);
        QCOMPARE(bar.liftedRect().size(), original.size());
        const int divider = bar.tabLayout().separator.top() + bar.tabOrigin().y();
        const auto stickyAt = [&](int y) {
            const QPoint point(original.center().x(), y);
            group.setLiftedTab(point, grab);
            group.setInsertionPreview(group.insertionIndex(point, oneTab), carried, true, oneTab);
            return bar.dropSticky();
        };
        for (int y = original.center().y(); y < divider; ++y) QVERIFY2(stickyAt(y), qPrintable(QString::number(y)));
        QVERIFY(!stickyAt(divider));
    }
};

WINDOW_SYSTEM_TEST_MAIN(StickyTabStripTest, "sticky-tab-strip", Gui)
#include "sticky_tab_strip_test.moc"
