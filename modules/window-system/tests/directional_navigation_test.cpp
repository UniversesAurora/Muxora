// SPDX-License-Identifier: MIT
// Where the direction commands go, from rectangles alone: the neighbor on
// that side, or around to the farthest one; the nearest across a gap, and
// the first in the layout on a tie; and back to the row it left. Real
// windows' rectangles, and the content that moves, are in movement and
// tab-group.
#include "fake_window_presenter.hpp"

#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

namespace {
struct Fixture {
    Fixture() { manager.setPresenter(&geometry); window = manager.createWindow(); }
    ~Fixture() { manager.setPresenter(nullptr); }
    TabId add(const QString& title, GroupId group = {}) { return manager.addTab(window, {title, QStringLiteral("test"), {}}, group); }
    GroupId groupOf(TabId tab) const { return manager.model().groupForTab(tab); }
    PaneId paneOf(TabId tab) const { return manager.model().tab(tab)->activePane; }
    // A tab in its own group beside `target`'s.
    TabId addBeside(const QString& title, TabId target, Placement side)
    {
        return manager.addTabToNewGroup(window, {title, QStringLiteral("test"), {}}, groupOf(target), side);
    }

    FakeWindowPresenter geometry;
    WindowManager manager;
    WindowId window;
};

QRect cell(int column, int row) { return {column * 100, row * 100, 100, 100}; }

void addDirections()
{
    QTest::addColumn<QString>("direction");
    for (const auto* direction : {"left", "right", "up", "down"}) QTest::newRow(direction) << QString::fromLatin1(direction);
}
} // namespace

class DirectionalNavigationTest final : public QObject {
    Q_OBJECT
private slots:
    // Two rows of two groups: from a group at the window's edge, each
    // direction goes around to the group at the other end of its own row
    // or column.
    void groupCommandsGoAroundTheirOwnRowOrColumn_data() { addDirections(); }
    void groupCommandsGoAroundTheirOwnRowOrColumn()
    {
        QFETCH(QString, direction);
        const auto run = [&](const QString& command, const auto& check) {
            Fixture f;
            const auto topLeft = f.add("top left");
            const auto topRight = f.addBeside("top right", topLeft, Placement::Right);
            const auto bottomLeft = f.addBeside("bottom left", topLeft, Placement::Bottom);
            const auto bottomRight = f.addBeside("bottom right", topRight, Placement::Bottom);
            f.geometry.groups = {{f.groupOf(topLeft), cell(0, 0)}, {f.groupOf(topRight), cell(1, 0)},
                                 {f.groupOf(bottomLeft), cell(0, 1)}, {f.groupOf(bottomRight), cell(1, 1)}};
            const auto source = direction == "left" || direction == "up" ? topLeft : bottomRight;
            const auto target = direction == "left" ? topRight : direction == "up" ? bottomLeft
                : direction == "right" ? bottomLeft : topRight;
            QVERIFY(f.manager.activateTab(source));
            const auto group = f.groupOf(source), targetGroup = f.groupOf(target);
            const auto pane = f.paneOf(source);
            const auto before = f.manager.model().centralGroups(f.window);
            QVERIFY2(f.manager.execute(command + direction, {}, f.window), qPrintable(command));
            QVERIFY(f.manager.model().validate());
            check(f, before, group, targetGroup, pane, target);
        };
        run("workspace.focusGroup.", [](Fixture& f, const auto&, GroupId, GroupId, PaneId, TabId target) {
            QCOMPARE(f.manager.context(f.window).tab, target);
        });
        run("workspace.moveTabToGroup.", [](Fixture& f, const auto&, GroupId, GroupId targetGroup, PaneId pane, TabId) {
            QCOMPARE(f.groupOf(f.manager.model().tabForPane(pane)), targetGroup);
        });
        run("pane.moveToGroup.", [](Fixture& f, const auto&, GroupId, GroupId, PaneId pane, TabId target) {
            QCOMPARE(f.manager.model().tabForPane(pane), target);
        });
        run("group.merge.", [](Fixture& f, const auto&, GroupId group, GroupId targetGroup, PaneId pane, TabId) {
            QVERIFY(!f.manager.model().group(group));
            QCOMPARE(f.groupOf(f.manager.model().tabForPane(pane)), targetGroup);
        });
        run("group.swap.", [](Fixture& f, auto expected, GroupId group, GroupId targetGroup, PaneId, TabId) {
            expected.swapItemsAt(expected.indexOf(group), expected.indexOf(targetGroup));
            QCOMPARE(f.manager.model().centralGroups(f.window), expected);
        });
    }

    // Moved past the window's edge, a group goes beyond the farthest one,
    // not before it.
    void aGroupMovedPastTheEdgeGoesBeyondTheFarthest_data() { addDirections(); }
    void aGroupMovedPastTheEdgeGoesBeyondTheFarthest()
    {
        QFETCH(QString, direction);
        Fixture f;
        const bool across = direction == "left" || direction == "right", first = direction == "left" || direction == "up";
        const auto side = across ? Placement::Right : Placement::Bottom;
        const auto a = f.add("a"), b = f.addBeside("b", a, side), c = f.addBeside("c", b, side);
        const auto place = [&](int index) { return across ? cell(index, 0) : cell(0, index); };
        f.geometry.groups = {{f.groupOf(a), place(0)}, {f.groupOf(b), place(1)}, {f.groupOf(c), place(2)}};
        const auto source = first ? a : c;
        const QVector<GroupId> expected = first ? QVector<GroupId>{f.groupOf(b), f.groupOf(c), f.groupOf(a)}
                                                : QVector<GroupId>{f.groupOf(c), f.groupOf(a), f.groupOf(b)};
        QVERIFY(f.manager.activateTab(source));
        QVERIFY(f.manager.execute("group.move." + direction, {}, f.window));
        QCOMPARE(f.manager.model().centralGroups(f.window), expected);
        QVERIFY(f.manager.model().validate());
    }

    void paneCommandsGoAroundTheirOwnRowOrColumn_data() { addDirections(); }
    void paneCommandsGoAroundTheirOwnRowOrColumn()
    {
        QFETCH(QString, direction);
        Fixture f;
        const auto tab = f.add("panes");
        const auto topLeft = f.paneOf(tab);
        const auto topRight = f.manager.splitPane(tab, topLeft, Placement::Right);
        const auto bottomLeft = f.manager.splitPane(tab, topLeft, Placement::Bottom);
        const auto bottomRight = f.manager.splitPane(tab, topRight, Placement::Bottom);
        f.geometry.panes = {{topLeft, cell(0, 0)}, {topRight, cell(1, 0)}, {bottomLeft, cell(0, 1)}, {bottomRight, cell(1, 1)}};
        const auto source = direction == "left" || direction == "up" ? topLeft : bottomRight;
        const auto target = direction == "left" ? topRight : direction == "up" ? bottomLeft
            : direction == "right" ? bottomLeft : topRight;
        QVERIFY(f.manager.focusPane(tab, source));
        QVERIFY(f.manager.execute("pane.focus." + direction, {}, f.window));
        QCOMPARE(f.manager.context(f.window).pane, target);
        QVERIFY(f.manager.focusPane(tab, source));
        auto expected = f.manager.model().panes(tab);
        expected.swapItemsAt(expected.indexOf(source), expected.indexOf(target));
        QVERIFY(f.manager.execute("pane.swap." + direction, {}, f.window));
        QCOMPARE(f.manager.model().panes(tab), expected);
        QCOMPARE(f.manager.context(f.window).pane, source);
    }

    // The one on the right faces the gap between the two on the left, a
    // little nearer the lower one or exactly between them.
    void acrossAGapTheNearestIsChosen_data()
    {
        QTest::addColumn<bool>("panes"); QTest::addColumn<bool>("lower");
        for (const bool panes : {false, true}) for (const bool lower : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(panes ? "panes" : "groups", lower ? "lower" : "between"))) << panes << lower;
    }
    void acrossAGapTheNearestIsChosen()
    {
        QFETCH(bool, panes); QFETCH(bool, lower);
        const QRect above(100, 100, 200, 200), below(100, 304, 200, 200), beside(400, lower ? 204 : 202, 200, 200);
        Fixture f;
        const auto top = f.add("top");
        if (panes) {
            const auto topPane = f.paneOf(top);
            const auto right = f.manager.splitPane(top, topPane, Placement::Right);
            const auto bottom = f.manager.splitPane(top, topPane, Placement::Bottom);
            f.geometry.panes = {{topPane, above}, {bottom, below}, {right, beside}};
            QVERIFY(f.manager.focusPane(top, right));
            QVERIFY(f.manager.execute("pane.focus.left", {}, f.window));
            QCOMPARE(f.manager.context(f.window).pane, lower ? bottom : topPane);
        } else {
            const auto right = f.addBeside("right", top, Placement::Right), bottom = f.addBeside("bottom", top, Placement::Bottom);
            f.geometry.groups = {{f.groupOf(top), above}, {f.groupOf(bottom), below}, {f.groupOf(right), beside}};
            QVERIFY(f.manager.activateTab(right));
            QVERIFY(f.manager.execute("workspace.focusGroup.left", {}, f.window));
            QCOMPARE(f.manager.context(f.window).tab, lower ? bottom : top);
        }
    }

    // A short row and a tall one on the left, one over the full height on
    // the right: coming back from the right reaches the row focus left, and
    // changing the axis starts over from where focus is then.
    void comingBackReachesTheRowItLeft_data()
    {
        QTest::addColumn<bool>("panes");
        QTest::newRow("groups") << false; QTest::newRow("panes") << true;
    }
    void comingBackReachesTheRowItLeft()
    {
        QFETCH(bool, panes);
        const QRect above(0, 0, 100, 60), below(0, 60, 100, 140), beside(100, 0, 100, 200);
        Fixture f;
        const auto tab = f.add("top");
        QUuid top = tab, right, bottom;
        if (panes) {
            top = f.paneOf(tab);
            right = f.manager.splitPane(tab, top, Placement::Right);
            bottom = f.manager.splitPane(tab, top, Placement::Bottom);
            f.geometry.panes = {{top, above}, {bottom, below}, {right, beside}};
        } else {
            right = f.addBeside("right", tab, Placement::Right);
            bottom = f.addBeside("bottom", tab, Placement::Bottom);
            f.geometry.groups = {{f.groupOf(top), above}, {f.groupOf(bottom), below}, {f.groupOf(right), beside}};
        }
        const auto focus = [&](QUuid target) { return panes ? f.manager.focusPane(tab, target) : f.manager.activateTab(target); };
        const auto go = [&](const QString& direction) {
            f.manager.execute((panes ? "pane.focus." : "workspace.focusGroup.") + direction, {}, f.window);
            return QUuid(panes ? f.manager.context(f.window).pane : f.manager.context(f.window).tab);
        };
        QVERIFY(focus(top));
        QCOMPARE(go("right"), right); QCOMPARE(go("left"), top); QCOMPARE(go("left"), right);
        QVERIFY(focus(bottom));
        QCOMPARE(go("right"), right); QCOMPARE(go("left"), bottom);
        QVERIFY(focus(top));
        QCOMPARE(go("down"), bottom); QCOMPARE(go("right"), right); QCOMPARE(go("left"), bottom);
    }

    // On an exact tie the layout's order decides, not the ids' hashes: they
    // are new each time.
    void aTieFollowsTheLayoutsOrder()
    {
        for (int attempt = 0; attempt < 8; ++attempt) {
            Fixture f;
            const auto top = f.add("top");
            const auto right = f.addBeside("right", top, Placement::Right), bottom = f.addBeside("bottom", top, Placement::Bottom);
            f.geometry.groups = {{f.groupOf(top), {100, 100, 200, 200}}, {f.groupOf(bottom), {100, 300, 200, 200}},
                                 {f.groupOf(right), {400, 200, 200, 200}}};
            QVERIFY(f.manager.activateTab(right));
            QVERIFY(f.manager.execute("workspace.focusGroup.left", {}, f.window));
            QCOMPARE(f.manager.context(f.window).tab, top);
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(DirectionalNavigationTest, "directional-navigation", Gui)
#include "directional_navigation_test.moc"
