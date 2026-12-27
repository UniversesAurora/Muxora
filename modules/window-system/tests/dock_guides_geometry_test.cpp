// SPDX-License-Identifier: MIT
// Contract: window-interaction-design.md docking targets. Pure geometry only.
// Dimensions: strip edge x extent x put-away bar visibility x global origin; groups
// that are short, narrow or displaced. What a drag shows is in
// quick-drag-presentation.
#include "docking/dock_guides.hpp"
#include <QHash>
#include <QtTest/QTest>
#include "support/test_main.hpp"
#include <iterator>

using namespace window_system;

namespace {
// How far a guide keeps from the given side of an area, outside it if negative.
int inset(const QRect& area, const QRect& guide, Edge side)
{
    switch (side) {
    case Edge::Left: return guide.left() - area.left();
    case Edge::Right: return area.right() - guide.right();
    case Edge::Top: return guide.top() - area.top();
    case Edge::Bottom: return area.bottom() - guide.bottom();
    }
    return -1;
}
} // namespace

class DockGuidesGeometryTest : public QObject {
    Q_OBJECT
private slots:
    void edgePairsFollowTheContentBounds_data();
    void edgePairsFollowTheContentBounds();
    void intersectingStripsAreOrderIndependent();
    void contentInputDoesNotLoseTheVerticalColumnTwice();
    void guidesAvoidVisibleStripsAndShortGroupHeaders_data();
    void guidesAvoidVisibleStripsAndShortGroupHeaders();
    void edgeGuidesStayInTheirOwnSideBand_data();
    void edgeGuidesStayInTheirOwnSideBand();
    void narrowGroupCrossStaysBesideItsWindowEdgePair_data();
    void narrowGroupCrossStaysBesideItsWindowEdgePair();
    void displacedGroupCrossAlignsWithItsEdgePair_data();
    void displacedGroupCrossAlignsWithItsEdgePair();
};

void DockGuidesGeometryTest::edgePairsFollowTheContentBounds_data()
{
    QTest::addColumn<int>("side"); QTest::addColumn<int>("extent");
    QTest::addColumn<bool>("putAway"); QTest::addColumn<QPoint>("origin");
    for (const auto side : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        for (int extent : {36, 90, 220}) for (bool putAway : {false, true})
            for (const auto origin : {QPoint(120, 70), QPoint(-1600, -800)})
                QTest::newRow(qPrintable(QString("edge-%1-extent-%2-put-away-%3-x-%4")
                    .arg(int(side)).arg(extent).arg(putAway).arg(origin.x()))) << int(side) << extent << putAway << origin;
}

void DockGuidesGeometryTest::edgePairsFollowTheContentBounds()
{
    QFETCH(int, side); QFETCH(int, extent); QFETCH(bool, putAway); QFETCH(QPoint, origin);
    const auto edge = Edge(side);
    const QRect bounds(origin, QSize(1200, 800));
    const int barExtent = putAway ? 22 : 0;
    QRect strip = bounds, barRect = bounds, content = bounds;
    switch (edge) {
    case Edge::Left:
        strip.setLeft(bounds.left() + barExtent); strip.setWidth(extent);
        barRect.setWidth(barExtent); content.setLeft(strip.right() + 1); break;
    case Edge::Right:
        strip.setRight(bounds.right() - barExtent); strip.setLeft(strip.right() + 1 - extent);
        barRect.setLeft(bounds.right() + 1 - barExtent); content.setRight(strip.left() - 1); break;
    case Edge::Top:
        strip.setTop(bounds.top() + barExtent); strip.setHeight(extent);
        barRect.setHeight(barExtent); content.setTop(strip.bottom() + 1); break;
    case Edge::Bottom:
        strip.setBottom(bounds.bottom() - barExtent); strip.setTop(strip.bottom() + 1 - extent);
        barRect.setTop(bounds.bottom() + 1 - barExtent); content.setBottom(strip.top() - 1); break;
    }
    const QHash<Edge, QRect> edgeBars = putAway ? QHash<Edge, QRect>{{edge, barRect}} : QHash<Edge, QRect>{};
    const auto guides = dockGuides(bounds, content, true, {{strip, edge}}, edgeBars, DockGuideArea::Content);
    QCOMPARE(guides.size(), 13);
    QHash<Edge, QRect> hiding, pinned;
    for (const auto& guide : guides) {
        QVERIFY(content.contains(guide.rect)); QVERIFY(!guide.rect.intersects(strip));
        if (putAway) QVERIFY(!guide.rect.intersects(barRect));
        if (guide.toEdge) (guide.pinned ? pinned : hiding).insert(guide.edge, guide.rect);
    }
    // At each side, pinning lies further in than hiding.
    for (const auto edgeValue : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        QVERIFY(hiding.contains(edgeValue) && pinned.contains(edgeValue));
        QVERIFY(inset(content, pinned.value(edgeValue), edgeValue) > inset(content, hiding.value(edgeValue), edgeValue));
    }
    for (qsizetype i = 0; i < guides.size(); ++i) for (qsizetype j = i + 1; j < guides.size(); ++j)
        QVERIFY(!guides[i].rect.intersects(guides[j].rect));
}

void DockGuidesGeometryTest::intersectingStripsAreOrderIndependent()
{
    const QRect bounds(-1000, -300, 1200, 800);
    QVector<DockStrip> strips{{QRect(-1000, -300, 90, 800), Edge::Left},
        {QRect(110, -300, 90, 800), Edge::Right}, {QRect(-1000, -300, 1200, 30), Edge::Top},
        {QRect(-1000, 470, 1200, 30), Edge::Bottom}};
    const QRect expected(-910, -270, 1020, 740);
    QCOMPARE(dockContentBounds(bounds, strips), expected);
    const auto first = dockGuides(bounds, bounds, true, strips);
    QCOMPARE(first.size(), 13);
    std::reverse(strips.begin(), strips.end());
    const auto second = dockGuides(bounds, bounds, true, strips);
    QCOMPARE(dockContentBounds(bounds, strips), expected);
    QCOMPARE(first.size(), second.size());
    for (qsizetype i = 0; i < first.size(); ++i) {
        QCOMPARE(first[i].rect, second[i].rect); QVERIFY(expected.contains(first[i].rect));
    }
}

void DockGuidesGeometryTest::contentInputDoesNotLoseTheVerticalColumnTwice()
{
    const QRect bounds(0, 0, 1200, 800), content(94, 4, 1102, 792);
    const QVector<DockStrip> strips{{QRect(4, 4, 90, 792), Edge::Left}};
    const auto guides = dockGuides(bounds, content, true, strips, {}, DockGuideArea::Content);
    QCOMPARE(guides.size(), 13);
    for (const auto& guide : guides) if (!guide.toEdge && guide.placement == Placement::Center)
        QVERIFY((guide.rect.center() - content.center()).manhattanLength() <= 2);
}

void DockGuidesGeometryTest::guidesAvoidVisibleStripsAndShortGroupHeaders_data()
{
    QTest::addColumn<int>("height"); QTest::newRow("short") << 90; QTest::newRow("normal") << 350;
}
void DockGuidesGeometryTest::guidesAvoidVisibleStripsAndShortGroupHeaders()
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
void DockGuidesGeometryTest::narrowGroupCrossStaysBesideItsWindowEdgePair_data()
{
    QTest::addColumn<int>("edge");
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        QTest::newRow(qPrintable(QString::number(int(edge)))) << int(edge);
}
void DockGuidesGeometryTest::narrowGroupCrossStaysBesideItsWindowEdgePair()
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
    QVERIFY(cells.value(Placement::Left).right() < center.left());
    QVERIFY(cells.value(Placement::Right).left() > center.right());
    QVERIFY(cells.value(Placement::Top).bottom() < center.top());
    QVERIFY(cells.value(Placement::Bottom).top() > center.bottom());
    for (const auto placement : {Placement::Left, Placement::Right}) QCOMPARE(cells.value(placement).center().y(), center.center().y());
    for (const auto placement : {Placement::Top, Placement::Bottom}) QCOMPARE(cells.value(placement).center().x(), center.center().x());
    for (auto cell = cells.cbegin(); cell != cells.cend(); ++cell)
        for (auto other = std::next(cell); other != cells.cend(); ++other) QVERIFY(!cell->intersects(*other));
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
void DockGuidesGeometryTest::displacedGroupCrossAlignsWithItsEdgePair_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<int>("offset");
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        for (const int offset : {-24, 24})
            QTest::newRow(qPrintable(QString("edge-%1-offset-%2").arg(int(edge)).arg(offset))) << int(edge) << offset;
}
void DockGuidesGeometryTest::displacedGroupCrossAlignsWithItsEdgePair()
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
void DockGuidesGeometryTest::edgeGuidesStayInTheirOwnSideBand_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<bool>("putAway");
    for (int edge : {int(Edge::Left), int(Edge::Right)}) for (bool putAway : {false, true})
        QTest::newRow(qPrintable(QString("side-%1-put-away-%2").arg(edge).arg(putAway))) << edge << putAway;
}
void DockGuidesGeometryTest::edgeGuidesStayInTheirOwnSideBand()
{
    QFETCH(int, edge); QFETCH(bool, putAway);
    const QRect bounds(120, 70, 1000, 600);
    QHash<Edge, QRect> edgeBars;
    if (putAway) edgeBars.insert(Edge(edge), edge == int(Edge::Left)
        ? QRect(bounds.left(), bounds.top(), 22, bounds.height())
        : QRect(bounds.right() - 21, bounds.top(), 22, bounds.height()));
    const auto middle = QRect(edge == int(Edge::Left) ? bounds.left() : bounds.center().x(),
        bounds.center().y() - 12, bounds.width() / 2 + 1, 27);
    const QVector<DockStrip> tabs{{QRect(bounds.left(), bounds.top(), bounds.width(), 27), Edge::Top}, {middle, Edge::Top}};
    const auto guides = dockGuides(bounds, bounds, true, tabs, edgeBars);
    QCOMPARE(guides.size(), 13);
    QRect hiding, pinned;
    for (const auto& guide : guides) if (guide.toEdge && guide.edge == Edge(edge)) {
        (guide.pinned ? pinned : hiding) = guide.rect;
        QVERIFY(bounds.contains(guide.rect));
        QCOMPARE(guide.rect.center().x() < bounds.center().x(), Edge(edge) == Edge::Left);
        for (const auto& strip : tabs) QVERIFY(!guide.rect.intersects(strip.rect));
        for (const auto& barRect : edgeBars) QVERIFY(!guide.rect.intersects(barRect));
    }
    QVERIFY(hiding.isValid() && pinned.isValid());
    QVERIFY(inset(bounds, pinned, Edge(edge)) > inset(bounds, hiding, Edge(edge)));
}

WINDOW_SYSTEM_TEST_MAIN(DockGuidesGeometryTest, "dock-guides-geometry", None)
#include "dock_guides_geometry_test.moc"
