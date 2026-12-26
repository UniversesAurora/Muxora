// SPDX-License-Identifier: MIT
#include "layout/tab_layout.hpp"

#include <QTest>

using namespace glass_ui;

namespace {

constexpr double kTolerance = 0.001;

bool within(const QRectF& outer, const QRectF& inner)
{
    // QRectF::contains() has it that nothing contains a rectangle without width.
    return inner.left() >= outer.left() - kTolerance && inner.right() <= outer.right() + kTolerance
        && inner.top() >= outer.top() - kTolerance && inner.bottom() <= outer.bottom() + kTolerance;
}

} // namespace

class TabLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void tabsFillTheBarWithoutLyingOverEachOther_data();
    void tabsFillTheBarWithoutLyingOverEachOther();
    void fewTabsAreSeenAtTheEndsOfALine();
    void currentTabIsWhole_data();
    void currentTabIsWhole();
    void tabsInRowsAreAsWideAsAsked();
    void rowsEndAtTheGreatestHeight();
    void tabIsInSightAfterScrollingToIt_data();
    void tabIsInSightAfterScrollingToIt();
};

void TabLayoutTest::tabsFillTheBarWithoutLyingOverEachOther_data()
{
    QTest::addColumn<TabArrangement>("arrangement");
    QTest::addColumn<bool>("apart");
    QTest::addColumn<int>("count");
    QTest::addColumn<int>("pinned");
    QTest::newRow("one") << TabArrangement::Row << false << 1 << 0;
    QTest::newRow("line") << TabArrangement::Row << false << 5 << 0;
    QTest::newRow("line with pinned ones") << TabArrangement::Row << false << 6 << 2;
    QTest::newRow("only pinned ones") << TabArrangement::Row << false << 3 << 3;
    QTest::newRow("line that is too long") << TabArrangement::Row << false << 30 << 2;
    QTest::newRow("pinned ones apart") << TabArrangement::Row << true << 9 << 3;
    QTest::newRow("only pinned ones, apart") << TabArrangement::Row << true << 3 << 3;
    QTest::newRow("too many pinned ones apart") << TabArrangement::Row << true << 30 << 20;
    QTest::newRow("rows") << TabArrangement::Rows << false << 23 << 2;
    QTest::newRow("rows, pinned ones apart") << TabArrangement::Rows << true << 23 << 4;
    QTest::newRow("column") << TabArrangement::Column << false << 6 << 0;
    QTest::newRow("column with two pinned ones") << TabArrangement::Column << false << 6 << 2;
    QTest::newRow("column with many pinned ones") << TabArrangement::Column << false << 12 << 9;
}

void TabLayoutTest::tabsFillTheBarWithoutLyingOverEachOther()
{
    QFETCH(const TabArrangement, arrangement);
    QFETCH(const bool, apart);
    QFETCH(const int, count);
    QFETCH(const int, pinned);
    const bool column = arrangement == TabArrangement::Column;
    const TabBarShape shape{.arrangement = arrangement, .pinnedApart = apart, .width = column ? 240.0 : 900.0, .height = column ? 600.0 : 0.0};
    const TabLayout layout = arrangeTabs(shape, count, pinned, count - 1);
    QCOMPARE(layout.count(), count);
    for (int i = 0; i < count; ++i) {
        const TabPlace& place = layout.places[i];
        QVERIFY(within(layout.area, place.rect));
        if (i == 0)
            continue;
        const TabPlace& before = layout.places[i - 1];
        if (place.line == before.line)
            QVERIFY(place.rect.left() >= before.rect.right() - kTolerance);
        else
            QVERIFY(place.rect.top() >= before.rect.bottom() - kTolerance);
    }
    // Nothing is left free at the end of a line.
    if (arrangement == TabArrangement::Row && pinned < count)
        QVERIFY(std::abs(layout.places.back().rect.right() - layout.area.right()) < kTolerance);
}

void TabLayoutTest::fewTabsAreSeenAtTheEndsOfALine()
{
    for (double scroll = 0; scroll < 9000; scroll += 330) {
        const TabLayout layout = arrangeTabs({.width = 700, .leastWidth = 120, .scroll = scroll}, 90, 0, 45);
        const auto pressed = std::ranges::count_if(layout.places, [](const TabPlace& place) { return place.rect.width() > 0 && place.rect.width() < 119; });
        QVERIFY2(pressed <= 8, qPrintable(QString::number(pressed)));
    }
}

void TabLayoutTest::currentTabIsWhole_data()
{
    QTest::addColumn<int>("current");
    QTest::newRow("first") << 0;
    QTest::newRow("in the middle") << 9;
    QTest::newRow("last") << 19;
}

void TabLayoutTest::currentTabIsWhole()
{
    QFETCH(const int, current);
    TabBarShape shape{.width = 700};
    const double range = arrangeTabs(shape, 20, 0, current).range;
    QVERIFY(range > 0);
    for (const double share : {0.0, 0.1, 0.5, 0.9, 1.0}) {
        shape.scroll = range * share;
        const TabLayout layout = arrangeTabs(shape, 20, 0, current);
        QVERIFY(layout.places[current].rect.width() >= shape.leastWidth - kTolerance);
        QVERIFY(within(layout.area, layout.places[current].rect));
    }
}

void TabLayoutTest::tabsInRowsAreAsWideAsAsked()
{
    for (double width = 200; width < 1000; width += 37) {
        const TabBarShape shape{.arrangement = TabArrangement::Rows, .width = width, .leastWidth = 150};
        const TabLayout layout = arrangeTabs(shape, 11, 2, 0);
        for (const TabPlace& place : layout.places)
            QVERIFY(place.rect.width() >= 150 - kTolerance);
    }
}

void TabLayoutTest::rowsEndAtTheGreatestHeight()
{
    const TabBarShape shape{.arrangement = TabArrangement::Rows, .width = 500, .height = 100};
    const TabLayout layout = arrangeTabs(shape, 40, 0, 0);
    QVERIFY(layout.height <= 100);
    QVERIFY(layout.range > 0);
    // No line is cut.
    for (const TabPlace& place : layout.places)
        QVERIFY(within(layout.view, place.rect) || place.rect.top() >= layout.view.bottom() - kTolerance);
}

void TabLayoutTest::tabIsInSightAfterScrollingToIt_data()
{
    QTest::addColumn<TabArrangement>("arrangement");
    QTest::newRow("line") << TabArrangement::Row;
    QTest::newRow("rows") << TabArrangement::Rows;
    QTest::newRow("column") << TabArrangement::Column;
}

void TabLayoutTest::tabIsInSightAfterScrollingToIt()
{
    QFETCH(const TabArrangement, arrangement);
    TabBarShape shape{.arrangement = arrangement, .width = 400, .height = 200};
    for (const int tab : {39, 20, 2, 38, 0}) {
        shape.scroll = scrollToTab(shape, arrangeTabs(shape, 40, 0, tab), 0, tab);
        const TabLayout layout = arrangeTabs(shape, 40, 0, tab);
        const QRectF rect = layout.places[tab].rect;
        QVERIFY(within(layout.view, rect));
        QVERIFY(rect.width() >= shape.leastWidth - kTolerance);
    }
}

QTEST_GUILESS_MAIN(TabLayoutTest)
#include "tab_layout_test.moc"
