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

// Folders with some tabs around them; the last one is folded.
std::vector<TabTraits> foldersOf(int count)
{
    std::vector<TabTraits> traits(count);
    for (const auto& [head, end] : {std::pair(3, 12), std::pair(12, 14), std::pair(20, 32), std::pair(35, 36)}) {
        for (int i = head; i < end; ++i)
            traits[i].head = head;
        traits[head].width = 70;
    }
    return traits;
}

} // namespace

class TabLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void tabsFillTheBarWithoutLyingOverEachOther_data();
    void tabsFillTheBarWithoutLyingOverEachOther();
    void fewTabsAreSeenAtTheEndsOfALine();
    void allTabsFitIntoTheNeededWidth();
    void snugTabsGiveUpTheirNamesBeforeAnyLeaves();
    void currentTabIsWhole_data();
    void currentTabIsWhole();
    void tabsInRowsAreAsWideAsAsked();
    void rowsEndAtTheGreatestHeight();
    void tabIsInSightAfterScrollingToIt_data();
    void tabIsInSightAfterScrollingToIt();
    void headStaysInSightWithItsTabs_data();
    void headStaysInSightWithItsTabs();
    void tabsOfAFolderMoveSteadily_data();
    void tabsOfAFolderMoveSteadily();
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

// Whether a button for the tabs out of sight is shown depends on it.
void TabLayoutTest::allTabsFitIntoTheNeededWidth()
{
    std::vector<TabTraits> traits(9);
    traits[4] = {70, 4};
    traits[5].head = traits[6].head = 4;
    for (const int pinned : {0, 1, 3}) {
        TabBarShape shape{.width = 300};
        shape.width = arrangeTabs(shape, 9, pinned, 0, traits).needed;
        QVERIFY(arrangeTabs(shape, 9, pinned, 0, traits).range < kTolerance);
        shape.width -= 1;
        QVERIFY(arrangeTabs(shape, 9, pinned, 0, traits).range > kTolerance);
    }
}

void TabLayoutTest::snugTabsGiveUpTheirNamesBeforeAnyLeaves()
{
    const std::vector<TabTraits> traits{{90}, {60}, {150}};
    TabBarShape shape{.snug = true};
    const double wanted = arrangeTabs(shape, 3, 0, -1, traits).needed;
    for (shape.width = wanted; shape.width >= 60; shape.width -= 7) {
        const TabLayout layout = arrangeTabs(shape, 3, 0, -1, traits);
        double end = 0;
        for (int i = 0; i < layout.count(); ++i) {
            const QRectF& rect = layout.places[i].rect;
            QVERIFY(std::abs(rect.left() - end) < kTolerance);
            QVERIFY(rect.width() >= 32 - kTolerance && rect.width() <= traits[i].width + kTolerance);
            end = rect.right();
        }
        QVERIFY(std::abs(end - std::max(shape.width, 3 * 32.0)) < kTolerance);
        QCOMPARE(layout.range > kTolerance, shape.width < 3 * 32);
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
    QTest::addColumn<bool>("snug");
    QTest::newRow("line") << TabArrangement::Row << false;
    QTest::newRow("rows") << TabArrangement::Rows << false;
    QTest::newRow("column") << TabArrangement::Column << false;
    QTest::newRow("snug line") << TabArrangement::Row << true;
    QTest::newRow("snug column") << TabArrangement::Column << true;
}

void TabLayoutTest::tabIsInSightAfterScrollingToIt()
{
    QFETCH(const TabArrangement, arrangement);
    QFETCH(const bool, snug);
    TabBarShape shape{.arrangement = arrangement, .snug = snug, .width = 400, .height = 200};
    for (const int tab : {39, 20, 2, 38, 0}) {
        const std::vector<TabTraits> traits = foldersOf(40);
        shape.scroll = scrollToTab(shape, arrangeTabs(shape, 40, 0, tab, traits), 0, tab, traits);
        const TabLayout layout = arrangeTabs(shape, 40, 0, tab, traits);
        const QRectF rect = layout.places[tab].rect;
        QVERIFY(within(layout.view, rect));
        if (snug)
            continue;
        QVERIFY(rect.width() >= (traits[tab].width > 0 ? traits[tab].width : shape.leastWidth) - kTolerance);
        const int head = traits[tab].head;
        QVERIFY(arrangement == TabArrangement::Rows || head < 0 || head == tab || !rect.intersects(layout.places[head].rect));
    }
}

void TabLayoutTest::headStaysInSightWithItsTabs_data()
{
    QTest::addColumn<TabArrangement>("arrangement");
    QTest::addColumn<int>("current");
    QTest::newRow("line") << TabArrangement::Row << -1;
    QTest::newRow("line, current one in the folder") << TabArrangement::Row << 8;
    QTest::newRow("line, current one after the folder") << TabArrangement::Row << 13;
    QTest::newRow("column") << TabArrangement::Column << -1;
}

void TabLayoutTest::headStaysInSightWithItsTabs()
{
    QFETCH(const TabArrangement, arrangement);
    QFETCH(const int, current);
    const bool line = arrangement == TabArrangement::Row;
    const std::vector<TabTraits> traits = foldersOf(40);
    TabBarShape shape{.arrangement = arrangement, .width = line ? 700.0 : 240.0, .height = 300};
    const double range = arrangeTabs(shape, 40, 0, current, traits).range;
    for (; shape.scroll < range; shape.scroll += 7) {
        const TabLayout layout = arrangeTabs(shape, 40, 0, current, traits);
        for (int i = 0; i < layout.count(); ++i) {
            if (traits[i].head < 0 || traits[i].head == i)
                continue;
            const QRectF& head = layout.places[traits[i].head].rect;
            const QRectF& rect = layout.places[i].rect;
            // At the right end they are pressed together.
            const double seen = line ? rect.width() - shape.leastWidth + 1 : std::min(rect.bottom(), layout.view.bottom()) - std::max({layout.view.top(), head.bottom(), rect.top()});
            if (seen <= kTolerance)
                continue;
            QVERIFY(line ? head.width() >= traits[traits[i].head].width - kTolerance : head.top() >= layout.view.top() - kTolerance && head.top() < layout.view.bottom());
            QVERIFY(!line || rect.left() >= head.right() - kTolerance);
        }
        for (int i = 1; line && i < layout.count(); ++i)
            QVERIFY(layout.places[i].rect.left() >= layout.places[i - 1].rect.right() - kTolerance);
    }
}

void TabLayoutTest::tabsOfAFolderMoveSteadily_data()
{
    headStaysInSightWithItsTabs_data();
}

// Without jumps where a head begins to stay or is pushed away. Only what gets
// too narrow to be seen gives its last two pixels to the next one.
void TabLayoutTest::tabsOfAFolderMoveSteadily()
{
    QFETCH(const TabArrangement, arrangement);
    QFETCH(const int, current);
    const bool line = arrangement == TabArrangement::Row;
    const std::vector<TabTraits> traits = foldersOf(40);
    TabBarShape shape{.arrangement = arrangement, .width = line ? 700.0 : 240.0, .height = 300};
    const double range = arrangeTabs(shape, 40, 0, current, traits).range;
    TabLayout before = arrangeTabs(shape, 40, 0, current, traits);
    for (; shape.scroll < range; shape.scroll += 1) {
        const TabLayout layout = arrangeTabs(shape, 40, 0, current, traits);
        for (int i = 0; i < layout.count(); ++i) {
            if (!layout.places[i].rect.intersects(layout.view) && !before.places[i].rect.intersects(layout.view))
                continue;
            const QPointF way = layout.places[i].rect.topLeft() - before.places[i].rect.topLeft();
            QVERIFY2(way.manhattanLength() < 5, qPrintable(QStringLiteral("%1 at %2: %3").arg(i).arg(shape.scroll).arg(way.manhattanLength())));
        }
        before = layout;
    }
}

QTEST_GUILESS_MAIN(TabLayoutTest)
#include "tab_layout_test.moc"
