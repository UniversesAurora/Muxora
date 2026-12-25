// SPDX-License-Identifier: MIT
// Tab strip design: independent sections in one expansion surface.
// In-memory widgets only; no show(), native input or visual assertions.
#include "tab_strip_harness.hpp"
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class MixedTabRowsTest final : public QObject {
    Q_OBJECT
private slots:
    void horizontalScrollingWinsOverSharedExpansion_data();
    void horizontalScrollingWinsOverSharedExpansion();
    void oneExpansionOpensBothCollapsingSections_data();
    void oneExpansionOpensBothCollapsingSections();
};

void MixedTabRowsTest::horizontalScrollingWinsOverSharedExpansion_data()
{
    QTest::addColumn<bool>("bottom"); QTest::addColumn<bool>("stickyWraps");
    for (bool bottom : {false, true}) for (bool stickyWraps : {false, true})
        QTest::newRow(qPrintable(QString("bottom-%1-sticky-wraps-%2").arg(bottom).arg(stickyWraps))) << bottom << stickyWraps;
}
void MixedTabRowsTest::horizontalScrollingWinsOverSharedExpansion()
{
    QFETCH(bool, bottom); QFETCH(bool, stickyWraps);
    TabStripController bar(defaultTheme(), stripEnvironment());
    bar.setAvailableSize({340, 500}); resize(bar, QSize(340, 500));
    for (int i = 0; i < 36; ++i) { const int n = bar.addTab({}, QString("Workspace %1").arg(i)); bar.setTabData(n, QUuid::createUuid()); }
    bar.setStickyCount(9);
    TabAppearance policy;
    policy.stickyTabsOnSeparateRow = true; policy.multiline = !stickyWraps; policy.stickyMultiline = stickyWraps;
    policy.showAllRows = policy.stickyShowAllRows = false; policy.wheelExpandRows = true;
    bar.setAppearance(policy, bottom ? TabBarPlacement::Bottom : TabBarPlacement::Top);
    int horizontal = -1;
    for (int i = 0; i < bar.tabLayout().laneList.size(); ++i) if (!bar.tabLayout().laneList[i].vertical) horizontal = i;
    QVERIFY(horizontal >= 0);
    const auto lane = bar.tabLayout().laneList[horizontal]; QVERIFY(lane.maximumOffset() > 0);
    QVERIFY(scrollAt(bar, lane.viewport.center() + bar.tabOrigin(), {0, -120}));
    QVERIFY(!bar.expanded()); QVERIFY(bar.tabLayout().laneList[horizontal].offset > lane.offset);
    const int preserved = bar.tabLayout().laneList[horizontal].offset;
    const int outer = bar.tabLayout().rowScrollLane; QVERIFY(outer >= 0);
    const auto bounds = bar.tabLayout().laneList[outer].viewport;
    const int y = stickyWraps ? bounds.top() + 2 : bounds.bottom() - 2;
    QVERIFY(scrollAt(bar, QPoint(bounds.left() + 3, y) + bar.tabOrigin(), {0, bottom ? 120 : -120}));
    QVERIFY(bar.expanded());
    QCOMPARE(bar.tabLayout().laneList[horizontal].offset, preserved);
}

void MixedTabRowsTest::oneExpansionOpensBothCollapsingSections_data()
{
    QTest::addColumn<bool>("overlay");
    QTest::newRow("push") << false; QTest::newRow("overlay") << true;
}
void MixedTabRowsTest::oneExpansionOpensBothCollapsingSections()
{
    QFETCH(bool, overlay);
    TabStripController bar(defaultTheme(), stripEnvironment());
    bar.setAvailableSize({340, 600}); resize(bar, QSize(340, 600));
    for (int i = 0; i < 36; ++i) { const int n = bar.addTab({}, QString("Workspace %1").arg(i)); bar.setTabData(n, QUuid::createUuid()); }
    bar.setStickyCount(9);
    TabAppearance policy;
    policy.stickyTabsOnSeparateRow = true; policy.multiline = policy.stickyMultiline = true;
    policy.showAllRows = policy.stickyShowAllRows = false;
    policy.rowExpansion = overlay ? TabRowExpansion::Overlay : TabRowExpansion::Push;
    bar.setAppearance(policy, TabBarPlacement::Top);
    const int closed = bar.reservedSize({340, 600}).height(); QVERIFY(bar.hiddenTabs() > 0);
    bar.setExpanded(true, false, false);
    QCOMPARE(bar.hiddenTabs(), 0);
    if (overlay) QCOMPARE(bar.reservedSize({340, 600}).height(), closed);
    else QVERIFY(bar.reservedSize({340, 600}).height() > closed);
    QVERIFY(bar.displaySize({340, 600}).height() > closed);
    bar.setExpanded(false, false, false);
    QVERIFY(bar.hiddenTabs() > 0); QCOMPARE(bar.reservedSize({340, 600}).height(), closed);
    bar.setDragExpanded(true);
    QCOMPARE(bar.hiddenTabs(), 0); QCOMPARE(bar.reservedSize({340, 600}).height(), closed);
    QVERIFY(bar.displaySize({340, 600}).height() > closed);
    bar.setDragExpanded(false); QCOMPARE(bar.reservedSize({340, 600}).height(), closed);
}

WINDOW_SYSTEM_TEST_MAIN(MixedTabRowsTest, "mixed-tab-rows", Gui)
#include "mixed_tab_rows_test.moc"
