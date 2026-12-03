// SPDX-License-Identifier: MIT
// Where the dock guides sit (dockGuides), from rectangles alone: clear of
// strips and short group headers, in their own side band, and beside their
// window's edge pair for narrow or displaced groups. What a drag shows on
// screen is checked in quick-drag-presentation.
#include "docking/dock_guides.hpp"
#include <QTest>

using namespace window_system;

class DragPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void guidesAvoidVisibleStripsAndShortGroupHeaders_data();
    void guidesAvoidVisibleStripsAndShortGroupHeaders();
    void edgeGuidesStayInTheirOwnSideBand_data();
    void edgeGuidesStayInTheirOwnSideBand();
    void narrowGroupCrossStaysBesideItsWindowEdgePair_data();
    void narrowGroupCrossStaysBesideItsWindowEdgePair();
    void displacedGroupCrossAlignsWithItsEdgePair_data();
    void displacedGroupCrossAlignsWithItsEdgePair();
};
void DragPresentationTest::guidesAvoidVisibleStripsAndShortGroupHeaders_data()
{
    QTest::addColumn<int>("height"); QTest::newRow("short") << 90; QTest::newRow("normal") << 350;
}
void DragPresentationTest::guidesAvoidVisibleStripsAndShortGroupHeaders()
{
    QFETCH(int, height);
    const QRect bounds(0, 0, 740, 450); const QRect group(0, 0, 120, height);
    const QRect header(0, 0, 740, 27);
    const auto guides = dockGuides(bounds, group, true, {{header, Edge::Top}});
    QCOMPARE(guides.size(), 13);
    for (const auto& guide : guides) {
        QVERIFY(!guide.rect.intersects(header));
        QVERIFY(bounds.contains(guide.rect));
        if (!guide.toEdge) {
            for (const auto& other : guides) if (other.toEdge) QVERIFY(!guide.rect.intersects(other.rect));
        }
    }
}
void DragPresentationTest::narrowGroupCrossStaysBesideItsWindowEdgePair_data()
{
    QTest::addColumn<int>("edge");
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        QTest::newRow(qPrintable(QString::number(int(edge)))) << int(edge);
}
void DragPresentationTest::narrowGroupCrossStaysBesideItsWindowEdgePair()
{
    QFETCH(int, edge); const auto direction = Edge(edge);
    const QRect bounds(100, 80, 800, 600);
    QRect group;
    switch (direction) {
    case Edge::Left: group = QRect(bounds.left(), bounds.top(), 100, bounds.height()); break;
    case Edge::Right: group = QRect(bounds.right() - 99, bounds.top(), 100, bounds.height()); break;
    case Edge::Top: group = QRect(bounds.left(), bounds.top(), bounds.width(), 100); break;
    case Edge::Bottom: group = QRect(bounds.left(), bounds.bottom() - 99, bounds.width(), 100); break;
    }
    const QVector<DockStrip> strips{{QRect(bounds.left(), bounds.top(), bounds.width(), 27), Edge::Top}};
    const auto guides = dockGuides(bounds, group, true, strips);
    QCOMPARE(guides.size(), 13);
    QRect cross, pair; QHash<Placement, QRect> cells;
    for (const auto& guide : guides) {
        QVERIFY(bounds.contains(guide.rect));
        for (const auto& strip : strips) QVERIFY(!guide.rect.intersects(strip.rect));
        if (!guide.toEdge) { cross = cross.united(guide.rect); cells.insert(guide.placement, guide.rect); }
        else if (guide.edge == direction) pair = pair.united(guide.rect);
    }
    QCOMPARE(cells.size(), 5); QVERIFY(!pair.isEmpty());
    for (const auto& guide : guides) if (guide.toEdge)
        for (const auto& cell : cells) QVERIFY(!cell.intersects(guide.rect));
    if (direction == Edge::Left) QCOMPARE(cross.left(), pair.right() + 3);
    if (direction == Edge::Right) QCOMPARE(cross.right(), pair.left() - 3);
    if (direction == Edge::Top) QCOMPARE(cross.top(), pair.bottom() + 3);
    if (direction == Edge::Bottom) QCOMPARE(cross.bottom(), pair.top() - 3);
    if (direction == Edge::Left || direction == Edge::Right) QCOMPARE(cross.center().y(), pair.center().y());
    else QCOMPARE(cross.center().x(), pair.center().x());
    const auto center = cells.value(Placement::Center);
    const int step = center.width() + 4;
    QCOMPARE(cells.value(Placement::Left), center.translated(-step, 0));
    QCOMPARE(cells.value(Placement::Right), center.translated(step, 0));
    QCOMPARE(cells.value(Placement::Top), center.translated(0, -step));
    QCOMPARE(cells.value(Placement::Bottom), center.translated(0, step));
    QCOMPARE(dockGuides(bounds, group, true, strips).size(), guides.size());
    const auto repeated = dockGuides(bounds, group, true, strips);
    for (int index = 0; index < guides.size(); ++index) QCOMPARE(repeated[index].rect, guides[index].rect);
    if (direction == Edge::Top || direction == Edge::Bottom) {
        // A full-width neighbouring header leaves no edge-parallel route.
        // Keep all five targets and place the complete cross beyond it.
        const QRect blocker(bounds.left(), direction == Edge::Top ? group.bottom() + 3 : group.top(), bounds.width(), 27);
        auto blockedStrips = strips; blockedStrips.append({blocker, Edge::Top});
        const auto shifted = dockGuides(bounds, group, true, blockedStrips);
        QCOMPARE(shifted.size(), 13);
        QRect shiftedCross; int targets = 0;
        for (const auto& guide : shifted) if (!guide.toEdge) {
            ++targets; shiftedCross = shiftedCross.united(guide.rect);
            QVERIFY(bounds.contains(guide.rect));
            for (const auto& strip : blockedStrips) QVERIFY(!guide.rect.intersects(strip.rect));
            for (const auto& other : shifted) if (other.toEdge) QVERIFY(!guide.rect.intersects(other.rect));
        }
        QCOMPARE(targets, 5);
        if (direction == Edge::Top) QCOMPARE(shiftedCross.top(), blocker.bottom() + 3);
        else QCOMPARE(shiftedCross.bottom(), blocker.top() - 3);
    }
}
void DragPresentationTest::displacedGroupCrossAlignsWithItsEdgePair_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<int>("offset");
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        for (const int offset : {-24, 24})
            QTest::newRow(qPrintable(QString("edge-%1-offset-%2").arg(int(edge)).arg(offset))) << int(edge) << offset;
}
void DragPresentationTest::displacedGroupCrossAlignsWithItsEdgePair()
{
    QFETCH(int, edge); QFETCH(int, offset); const auto side = Edge(edge);
    // Non-zero, negative coordinates also exercise logical desktop geometry.
    const QRect bounds(-200, 80, 800, 600);
    const bool vertical = side == Edge::Left || side == Edge::Right;
    QRect group;
    if (vertical) group = QRect(side == Edge::Left ? bounds.left() : bounds.right() - 99,
        bounds.center().y() - 139 + offset, 100, 280);
    else group = QRect(bounds.center().x() - 139 + offset,
        side == Edge::Top ? bounds.top() : bounds.bottom() - 99, 280, 100);
    const auto guides = dockGuides(bounds, group);
    QCOMPARE(guides.size(), 13);
    QRect cross, pair;
    for (const auto& guide : guides) {
        QVERIFY(bounds.contains(guide.rect));
        if (!guide.toEdge) cross = cross.united(guide.rect);
        else if (guide.edge == side) pair = pair.united(guide.rect);
    }
    QVERIFY(!cross.isEmpty()); QVERIFY(!pair.isEmpty());
    if (vertical) QCOMPARE(cross.center().y(), pair.center().y());
    else QCOMPARE(cross.center().x(), pair.center().x());
    if (side == Edge::Left) QCOMPARE(cross.left() - pair.right() - 1, 2);
    if (side == Edge::Right) QCOMPARE(pair.left() - cross.right() - 1, 2);
    if (side == Edge::Top) QCOMPARE(cross.top() - pair.bottom() - 1, 2);
    if (side == Edge::Bottom) QCOMPARE(pair.top() - cross.bottom() - 1, 2);
    for (const auto& guide : guides) if (!guide.toEdge)
        for (const auto& other : guides) if (other.toEdge) QVERIFY(!guide.rect.intersects(other.rect));
}
void DragPresentationTest::edgeGuidesStayInTheirOwnSideBand_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<bool>("rail");
    for (int edge : {int(Edge::Left), int(Edge::Right)}) for (bool rail : {false, true})
        QTest::newRow(qPrintable(QString("side-%1-rail-%2").arg(edge).arg(rail))) << edge << rail;
}
void DragPresentationTest::edgeGuidesStayInTheirOwnSideBand()
{
    QFETCH(int, edge); QFETCH(bool, rail);
    const QRect bounds(120, 70, 1000, 600);
    QHash<Edge, QRect> rails;
    if (rail) rails.insert(Edge(edge), edge == int(Edge::Left)
        ? QRect(bounds.left(), bounds.top(), 22, bounds.height())
        : QRect(bounds.right() - 21, bounds.top(), 22, bounds.height()));
    const auto middle = QRect(edge == int(Edge::Left) ? bounds.left() : bounds.center().x(),
        bounds.center().y() - 12, bounds.width() / 2 + 1, 27);
    const QVector<DockStrip> tabs{{QRect(bounds.left(), bounds.top(), bounds.width(), 27), Edge::Top}, {middle, Edge::Top}};
    const auto guides = dockGuides(bounds, bounds, true, tabs, rails);
    QCOMPARE(guides.size(), 13);
    int count = 0;
    for (const auto& guide : guides) if (guide.toEdge && guide.edge == Edge(edge)) {
        ++count; QVERIFY(bounds.contains(guide.rect));
        for (const auto& strip : tabs) QVERIFY(!guide.rect.intersects(strip.rect));
        for (const auto& railRect : rails) QVERIFY(!guide.rect.intersects(railRect));
        const int offset = 6 + (rail ? 22 : 0) + (guide.pinned ? 28 : 0);
        if (edge == int(Edge::Left)) QCOMPARE(guide.rect.left(), bounds.left() + offset);
        else QCOMPARE(bounds.right() - guide.rect.right(), offset);
    }
    QCOMPARE(count, 2);
}

QTEST_MAIN(DragPresentationTest)
#include "drag_presentation_test.moc"
