// SPDX-License-Identifier: MIT
// What a point of a window's docking area means to a drag, from rectangles
// alone: every guide on every edge drops where it shows, a shown cross keeps
// its group until the pointer leaves it, and strips and rails take what is
// over them. Carrying a real tab there is in quick-drag-drops.
#include "docking/drop_target.hpp"
#include <QtTest/QTest>
#include "support/test_main.hpp"
#include <functional>

using namespace window_system;

namespace {
constexpr int stripHeight = 30, railExtent = 24, narrow = 100;

// A central group and a narrow group pinned to `side`, each with its strip
// on top, and a rail along the opposite edge.
struct Surface final : DropSurface {
    explicit Surface(Edge side) : side(side), rail(side == Edge::Left ? Edge::Right : side == Edge::Right ? Edge::Left
                                                   : side == Edge::Top ? Edge::Bottom : Edge::Top)
    {
        const auto window = model.createWindow(WindowKind::Workbench);
        central = model.groupForTab(model.addTab(window, QStringLiteral("Central")));
        const auto tab = model.addTab(window, QStringLiteral("Pinned"));
        model.moveTabToEdge(tab, side, true);
        pinned = model.groupForTab(tab);
        auto whole = bounds, own = bounds, bar = bounds;
        switch (side) {
        case Edge::Left: own.setWidth(narrow); whole.setLeft(own.right() + 1); bar.setLeft(bar.right() + 1 - railExtent); whole.setRight(bar.left() - 1); break;
        case Edge::Right: own.setLeft(own.right() + 1 - narrow); whole.setRight(own.left() - 1); bar.setWidth(railExtent); whole.setLeft(bar.right() + 1); break;
        case Edge::Top: own.setHeight(narrow); whole.setTop(own.bottom() + 1); bar.setTop(bar.bottom() + 1 - railExtent); whole.setBottom(bar.top() - 1); break;
        case Edge::Bottom: own.setTop(own.bottom() + 1 - narrow); whole.setBottom(own.top() - 1); bar.setHeight(railExtent); whole.setTop(bar.bottom() + 1); break;
        }
        groups = {{central, whole}, {pinned, own}};
        railRect = bar;
    }
    static QRect strip(QRect group) { group.setHeight(stripHeight); return group; }
    QRect globalRect() const override { return bounds; }
    QHash<GroupId, QRect> groupRects() const override { return groups; }
    QRect groupContentRect(GroupId group) const override { return groups.value(group).adjusted(0, stripHeight, 0, 0); }
    QRect centralRectGlobal() const override { return groups.value(central); }
    QHash<GroupId, QRect> tabBarRects() const override { return {{central, titleBar.isEmpty() ? strip(groups.value(central)) : titleBar}, {pinned, strip(groups.value(pinned))}}; }
    QVector<DockStrip> dockStrips() const override { return {{strip(groups.value(central)), Edge::Top}, {strip(groups.value(pinned)), Edge::Top}}; }
    QHash<Edge, QRect> edgeBarRects() const override { return {{rail, railRect}}; }
    int edgeTabInsertionIndex(Edge, QPoint, QRect) const override { return 2; }
    QRect edgeTabInsertionRect(Edge, int) const override { return railRect; }
    DropTarget at(QPoint point, const DropTarget* shown = nullptr) const
    {
        DropQuery query;
        query.global = point; query.shown = shown; query.edgeThickness = railExtent;
        return dropTargetAt(*this, model, query);
    }

    const QRect bounds{100, 50, 900, 700};
    Edge side, rail;
    LayoutModel model;
    GroupId central, pinned;
    QHash<GroupId, QRect> groups;
    QRect railRect;
    QRect titleBar;
};

void addSides()
{
    QTest::addColumn<Edge>("side");
    QTest::newRow("left") << Edge::Left; QTest::newRow("right") << Edge::Right;
    QTest::newRow("top") << Edge::Top; QTest::newRow("bottom") << Edge::Bottom;
}
} // namespace

class DropTargetTest final : public QObject {
    Q_OBJECT
private slots:
    // The five guides of a group and the two of each edge, over a wide group
    // and over one narrower than its own cross.
    void everyGuideDropsWhereItShows_data() { addSides(); }
    void everyGuideDropsWhereItShows()
    {
        QFETCH(Edge, side);
        const Surface surface(side);
        for (const auto group : {surface.central, surface.pinned}) {
            const auto shown = surface.at(surface.groupContentRect(group).center());
            QCOMPARE(shown.group, group);
            QCOMPARE(shown.guides.size(), 13);
            for (const auto& guide : shown.guides) {
                const auto target = surface.at(guide.rect.center(), &shown);
                QVERIFY(selectsGuide(target, guide));
                if (!guide.toEdge) QCOMPARE(target.group, group);
                for (const auto& other : target.guides) QCOMPARE(selectsGuide(target, other), other.rect == guide.rect);
            }
        }
    }

    // A narrow group's cross lies over its neighbour. Between its arms the
    // group stays the target, though nothing would drop; past the cross, or
    // with no cross shown, the neighbour is.
    void aShownCrossKeepsItsGroupUntilThePointerLeaves_data() { addSides(); }
    void aShownCrossKeepsItsGroupUntilThePointerLeaves()
    {
        QFETCH(Edge, side);
        const Surface surface(side);
        const auto shown = surface.at(surface.groupContentRect(surface.pinned).center());
        QRect cross;
        for (const auto& guide : shown.guides) if (!guide.toEdge) cross = cross.united(guide.rect);
        // The corner of the cross that reaches furthest over the neighbour.
        const auto inner = side == Edge::Left || side == Edge::Top ? cross.bottomRight() : cross.topLeft();
        QVERIFY(surface.groups.value(surface.central).contains(inner));
        const auto held = surface.at(inner, &shown);
        QCOMPARE(held.group, surface.pinned);
        QVERIFY(!held.accepted);
        QCOMPARE(surface.at(inner).group, surface.central);
        QCOMPARE(surface.at(surface.groupContentRect(surface.central).center(), &shown).group, surface.central);
    }

    void stripsAndRailsInsertAndTheirSurroundingsDoNothing()
    {
        const Surface surface(Edge::Left);
        const auto strip = surface.at(Surface::strip(surface.groups.value(surface.central)).center());
        QVERIFY(strip.accepted && strip.toTabBar && !strip.toEdge && !strip.toEdgeBar);
        QCOMPARE(strip.group, surface.central);
        // The bar of a window with a single group is in its title, above all this.
        Surface titled(Edge::Left);
        titled.titleBar = QRect(titled.bounds.left(), titled.bounds.top() - 40, 300, 34);
        const auto title = titled.at(titled.titleBar.center());
        QVERIFY(title.accepted && title.toTabBar);
        QCOMPARE(title.group, titled.central);
        QVERIFY(!titled.at(titled.titleBar.center() + QPoint(300, 0)).accepted);
        const auto rail = surface.at(surface.railRect.center());
        QVERIFY(rail.accepted && rail.toEdgeBar && !rail.toTabBar && !rail.pinned);
        QCOMPARE(rail.edge, surface.rail); QCOMPARE(rail.insertionIndex, 2);
        const auto content = surface.groupContentRect(surface.central);
        QVERIFY(!surface.at(content.center() + QPoint(120, 120)).accepted);
        QVERIFY(surface.at(surface.bounds.topLeft() - QPoint(5, 5)).guides.isEmpty());
    }

    void captionsDescribeEachAcceptedDrop()
    {
        const Surface surface(Edge::Left);
        const auto shown = surface.at(surface.groupContentRect(surface.central).center());
        const auto guideAt = [&](const std::function<bool(const DockGuide&)>& match) {
            for (const auto& guide : shown.guides) if (match(guide)) return surface.at(guide.rect.center(), &shown);
            return DropTarget{};
        };
        const auto center = guideAt([](const DockGuide& g) { return !g.toEdge && g.placement == Placement::Center; });
        QCOMPARE(dropCaption(center, 1, false), QStringLiteral("Add to this tab group"));
        QCOMPARE(dropCaption(center, 3, true), QStringLiteral("Merge 3 tabs"));
        const auto adjacent = guideAt([](const DockGuide& g) { return !g.toEdge && g.placement == Placement::Right; });
        QCOMPARE(dropCaption(adjacent, 1, false), QStringLiteral("Create adjacent tab group"));
        QCOMPARE(dropCaption(adjacent, 2, true), QStringLiteral("Dock while preserving tab groups"));
        const auto pinned = guideAt([](const DockGuide& g) { return g.toEdge && g.pinned; });
        QCOMPARE(dropCaption(pinned, 1, false), QStringLiteral("Pin in sidebar"));
        const auto hidden = guideAt([](const DockGuide& g) { return g.toEdge && !g.pinned; });
        QCOMPARE(dropCaption(hidden, 1, false), QStringLiteral("Auto-hide on sidebar"));
        const auto rail = surface.at(surface.railRect.center());
        QCOMPARE(dropCaption(rail, 2, false), QStringLiteral("Insert 2 sidebar tabs"));
    }
};

WINDOW_SYSTEM_TEST_MAIN(DropTargetTest, "drop-target", None)
#include "drop_target_test.moc"
