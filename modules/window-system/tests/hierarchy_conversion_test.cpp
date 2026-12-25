// SPDX-License-Identifier: MIT
// Turning groups into tabs, tabs into groups and panes into tabs, without
// windows. Live content and bars through them are in quick-workspace-content,
// and the picker for a target in quick-dialogs.
#include <window_system/window_manager.hpp>
#include <QJsonObject>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
namespace {
LayoutTree nodeById(LayoutTree tree, QUuid id) {
    if (!tree || tree->id == id)
        return tree;
    if (auto found = nodeById(tree->first, id))
        return found;
    return nodeById(tree->second, id);
}
QSet<PaneId> paneSet(const LayoutModel &model) {
    QSet<PaneId> panes;
    for (const auto &tab : model.tabs())
        for (const auto pane : model.panes(tab.id))
            panes.insert(pane);
    return panes;
}
} // namespace
class HierarchyConversionTest final : public QObject {
    Q_OBJECT
  private slots:
    void groupToTabKeepsIdentityAndEveryOriginalPaneSubtree();
    void wholeGroupAndTabMoveIntoTargetPane_data();
    void wholeGroupAndTabMoveIntoTargetPane();
    void tabToGroupKeepsItsSideAndTheOriginalActiveTab_data();
    void tabToGroupKeepsItsSideAndTheOriginalActiveTab();
    void invalidConversionsAreAtomic();
    void extractingPaneCreatesATabInTheCurrentGroup();
    void commandsUseExplicitSourceAndTargetWithoutChangingSelectionFirst();
    void tabsShowTheTitleOfTheirContentUntilTheyHaveAName();
};

void HierarchyConversionTest::groupToTabKeepsIdentityAndEveryOriginalPaneSubtree() {
    LayoutModel model;
    const auto window = model.createWindow();
    const auto first = model.addTab(window, "First");
    const auto group = model.groupForTab(first);
    const auto firstPane = model.tab(first)->activePane;
    QVERIFY(!model.splitPane(first, firstPane, Placement::Bottom).isNull());
    const auto second = model.addTab(window, "Second", group);
    const auto third = model.addTab(window, "Third", group);
    QVERIFY(model.activateTab(second));
    QVERIFY(model.setTabColor(second, "red"));
    const auto firstTree = model.tab(first)->panes, thirdTree = model.tab(third)->panes;
    const auto panes = paneSet(model);
    const auto active = model.tab(second)->activePane;
    const auto revision = model.revision();
    QCOMPARE(model.convertGroupToTab(group), second);
    QCOMPARE(model.revision(), revision + 1);
    QVERIFY(model.validate());
    QCOMPARE(model.group(group)->tabs, QVector<TabId>{second});
    QCOMPARE(model.tab(second)->activePane, active);
    QCOMPARE(model.tab(second)->title, QStringLiteral("Second"));
    QCOMPARE(model.tab(second)->colorId, QStringLiteral("red"));
    QCOMPARE(paneSet(model), panes);
    QCOMPARE(nodeById(model.tab(second)->panes, firstTree->id), firstTree);
    QCOMPARE(nodeById(model.tab(second)->panes, thirdTree->id), thirdTree);
    LayoutModel restored;
    QVERIFY(restored.fromJson(model.toJson()));
    QCOMPARE(restored.toJson(), model.toJson());
}

void HierarchyConversionTest::wholeGroupAndTabMoveIntoTargetPane_data() {
    QTest::addColumn<bool>("wholeGroup");
    QTest::addColumn<int>("direction");
    for (bool group : {false, true})
        for (auto place : {Placement::Left, Placement::Right, Placement::Top, Placement::Bottom})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(group).arg(int(place))))
                << group << int(place);
}
void HierarchyConversionTest::wholeGroupAndTabMoveIntoTargetPane() {
    QFETCH(bool, wholeGroup);
    QFETCH(int, direction);
    LayoutModel model;
    const auto owner = model.createWindow();
    const auto target = model.addTab(owner, "Target");
    const auto targetPane = model.tab(target)->activePane;
    const auto floatWindow = model.createWindow(WindowKind::Floating, owner);
    const auto source = model.addTab(floatWindow, "Source");
    const auto sourceGroup = model.groupForTab(source);
    QVERIFY(!model.splitPane(source, model.tab(source)->activePane, Placement::Bottom).isNull());
    if (wholeGroup)
        QVERIFY(!model.addTab(floatWindow, "Other", sourceGroup).isNull());
    const auto originalTree = model.tab(source)->panes;
    const auto panes = paneSet(model);
    const auto revision = model.revision();
    const auto result = wholeGroup
                            ? model.moveGroupIntoTab(sourceGroup, target, targetPane, Placement(direction))
                            : model.moveTabIntoTab(source, target, targetPane, Placement(direction));
    QVERIFY2(result, qPrintable(result.error));
    QCOMPARE(model.revision(), revision + 1);
    QVERIFY(model.validate());
    QCOMPARE(paneSet(model), panes);
    QVERIFY(!model.window(floatWindow));
    QVERIFY(!model.group(sourceGroup));
    QVERIFY(!model.tab(source));
    QCOMPARE(nodeById(model.tab(target)->panes, originalTree->id), originalTree);
    const auto root = model.tab(target)->panes;
    QCOMPARE(root->orientation, direction <= int(Placement::Right) ? Qt::Horizontal : Qt::Vertical);
    const auto targetLeaf =
        direction == int(Placement::Left) || direction == int(Placement::Top) ? root->second : root->first;
    QVERIFY(targetLeaf->isLeaf());
    QCOMPARE(targetLeaf->itemId, targetPane);
}

void HierarchyConversionTest::tabToGroupKeepsItsSideAndTheOriginalActiveTab_data() {
    QTest::addColumn<int>("edge");
    QTest::addColumn<bool>("otherTab");
    for (int edge = -1; edge < 4; ++edge)
        for (bool other : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(edge).arg(other))) << edge << other;
}
void HierarchyConversionTest::tabToGroupKeepsItsSideAndTheOriginalActiveTab() {
    QFETCH(int, edge);
    QFETCH(bool, otherTab);
    LayoutModel model;
    const auto window = model.createWindow();
    const auto tab = model.addTab(window, "Original");
    if (edge >= 0)
        QVERIFY(model.moveTabToEdge(tab, Edge(edge), true));
    const auto originalGroup = model.groupForTab(tab);
    TabId other;
    if (otherTab)
        other = model.addTab(window, "Other", originalGroup);
    const auto pane = model.tab(tab)->activePane;
    QVERIFY(!model.splitPane(tab, pane, Placement::Right).isNull());
    const auto active = model.tab(tab)->activePane;
    const auto panes = paneSet(model);
    const auto revision = model.revision();
    const auto result = model.convertTabToGroup(tab, Placement::Top);
    QVERIFY(!result.isNull());
    QCOMPARE(model.revision(), revision + 1);
    QVERIFY(model.validate());
    QCOMPARE(paneSet(model), panes);
    QCOMPARE(model.group(result)->tabs.size(), 2);
    QCOMPARE(model.group(result)->activeTab, tab);
    QCOMPARE(model.tab(tab)->activePane, active);
    QCOMPARE(model.panes(tab), QVector<PaneId>{active});
    QCOMPARE(model.group(result)->location, edge < 0 ? GroupLocation::Central : GroupLocation::Pinned);
    if (edge >= 0)
        QCOMPARE(model.group(result)->edge, Edge(edge));
    QCOMPARE(result == originalGroup, !otherTab);
    if (otherTab)
        QCOMPARE(model.group(originalGroup)->tabs, QVector<TabId>{other});
}

void HierarchyConversionTest::invalidConversionsAreAtomic() {
    LayoutModel model;
    const auto window = model.createWindow();
    const auto first = model.addTab(window, "First");
    const auto group = model.groupForTab(first);
    const auto second = model.addTab(window, "Second");
    const auto before = model.toJson();
    const auto revision = model.revision();
    QVERIFY(!model.moveTabIntoTab(first, first));
    QVERIFY(!model.moveTabIntoTab(first, second, QUuid::createUuid()));
    QVERIFY(!model.moveGroupIntoTab(group, second));
    QVERIFY(model.convertGroupToTab(group, Placement::Center).isNull());
    QVERIFY(model.convertTabToGroup(first, Placement::Center).isNull());
    QCOMPARE(model.toJson(), before);
    QCOMPARE(model.revision(), revision);
}

void HierarchyConversionTest::extractingPaneCreatesATabInTheCurrentGroup() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {"Source", "test", {}});
    const auto firstPane = manager.model().tab(tab)->activePane;
    const auto secondPane = manager.splitPane(tab, firstPane, Placement::Bottom);
    const auto group = manager.model().groupForTab(tab);
    const auto extracted = manager.extractPaneToTab(tab, secondPane);
    QVERIFY(!extracted.isNull());
    QCOMPARE(manager.model().groupForTab(extracted), group);
    QCOMPARE(manager.model().panes(extracted), QVector<PaneId>{secondPane});
    QCOMPARE(manager.extractPaneToTab(extracted, secondPane), extracted);
}

void HierarchyConversionTest::commandsUseExplicitSourceAndTargetWithoutChangingSelectionFirst() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto source = manager.addTab(window, {"Source", "test", {}});
    const auto target = manager.addTab(window, {"Target", "test", {}});
    const auto targetPane = manager.model().tab(target)->activePane;
    auto context = manager.context(window);
    context.tab = source;
    context.pane = manager.model().tab(source)->activePane;
    context.args = {{"targetTab", target}, {"targetPane", targetPane}, {"placement", int(Placement::Bottom)}};
    QVERIFY(manager.executeInContext("tab.moveIntoTab", context));
    QVERIFY(!manager.model().tab(source));
    QCOMPARE(manager.model().panes(target).size(), 2);
}

void HierarchyConversionTest::tabsShowTheTitleOfTheirContentUntilTheyHaveAName() {
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {"Shell", "test"});
    const auto first = manager.model().tab(tab)->activePane;
    const auto title = [&](TabId id) { return manager.model().tab(id)->title; };
    QVERIFY(manager.setPaneTitle(first, "vim"));
    QCOMPARE(title(tab), QStringLiteral("vim"));

    // That of the active pane, whichever changes.
    const auto second = manager.splitPane(tab, first, Placement::Right);
    QVERIFY(manager.setPaneTitle(second, "top"));
    QCOMPARE(title(tab), QStringLiteral("top"));
    QVERIFY(manager.setPaneTitle(first, "less"));
    QCOMPARE(title(tab), QStringLiteral("top"));
    QVERIFY(manager.focusPane(tab, first));
    QCOMPARE(title(tab), QStringLiteral("less"));

    // A name stays, also when panes come and go or the layout is restored.
    QVERIFY(manager.renameTab(tab, "Mine"));
    QVERIFY(manager.setPaneTitle(first, "man"));
    const auto other = manager.addTab(window, {"Other", "test"});
    const auto third = manager.model().tab(other)->activePane;
    QVERIFY(manager.movePane(other, third, tab, first, Placement::Bottom));
    QCOMPARE(title(tab), QStringLiteral("Mine"));
    WindowManager restored;
    QVERIFY(restored.restoreLayout(manager.saveLayout()));
    QVERIFY(restored.setPaneTitle(third, "still"));
    QCOMPARE(restored.model().tab(tab)->title, QStringLiteral("Mine"));

    // Without it the content is in charge again.
    QVERIFY(manager.renameTab(tab, {}));
    QVERIFY(manager.focusPane(tab, first));
    QCOMPARE(title(tab), QStringLiteral("man"));
    QVERIFY(manager.closePane(tab, first));
    QVERIFY(title(tab) == QStringLiteral("top") || title(tab) == QStringLiteral("Other"));
    QCOMPARE(title(tab), manager.paneOptions(manager.model().tab(tab)->activePane).title);
}

WINDOW_SYSTEM_TEST_MAIN(HierarchyConversionTest, "hierarchy-conversion", Gui)
#include "hierarchy_conversion_test.moc"
