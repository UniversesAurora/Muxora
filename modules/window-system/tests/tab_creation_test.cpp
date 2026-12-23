// SPDX-License-Identifier: MIT
// Where new tabs go and the commands that make them, without windows. The
// strip's new tab buttons are in extension-api.
#include <window_system/window_manager.hpp>
#include "commands/menu_description.hpp"

#include <QJsonObject>
#include <QPointer>
#include <QTest>
#include <memory>

using namespace window_system;

namespace {
TabId add(WindowManager& manager, WindowId window, const QString& title, GroupId group = {}, int index = -1)
{
    return manager.addTab(window, {title, "test.label", {}}, group, index);
}
void registerCreation(WindowManager& manager, const QString& id, QVector<CommandContext>& received)
{
    manager.commands().add({id, id, "Test", {}, {}, [&manager, &received](const CommandContext& ctx) {
        received.append(ctx);
        return !add(manager, ctx.window, "Created", ctx.group).isNull();
    }});
}
} // namespace

class TabCreationTest final : public QObject {
    Q_OBJECT
private slots:
    void positionFollowsActiveTab_data();
    void positionFollowsActiveTab();
    void explicitIndexOverridesBehaviorAndModelStillAppends();
    void invalidInsertionLeavesTheLayoutUnchanged();
    void settingRoundTripsAndOmissionDefaultsToAfterActive();
    void creationCanStartInAnEmptyWindow();
    void aTabOpenedFromAnEdgeGoesToTheCentre();
    void catalogValidationIsAtomicAndDisabledCommandsDoNotCreate();
    void staleTargetFromEnabledCallbackCannotCreateElsewhere();
    void executionMayDestroyManager();
};

void TabCreationTest::positionFollowsActiveTab_data()
{
    QTest::addColumn<int>("position"); QTest::addColumn<int>("index");
    QTest::newRow("beginning") << int(NewTabPosition::Beginning) << 0;
    QTest::newRow("before-active") << int(NewTabPosition::BeforeActive) << 1;
    QTest::newRow("after-active-default") << int(NewTabPosition::AfterActive) << 2;
    QTest::newRow("end") << int(NewTabPosition::End) << 3;
}
void TabCreationTest::positionFollowsActiveTab()
{
    QFETCH(int, position); QFETCH(int, index);
    WindowManager manager; const auto window = manager.createWindow();
    const auto first = add(manager, window, "First");
    const auto second = add(manager, window, "Second");
    const auto third = add(manager, window, "Third");
    const auto group = manager.model().groupForTab(first);
    QVector<TabId> expected{first, second, third};
    QVERIFY(manager.activateTab(second));
    auto behavior = manager.behavior(); behavior.newTabPosition = NewTabPosition(position); manager.setBehavior(behavior);
    const auto created = add(manager, window, "New", group); QVERIFY(!created.isNull());
    expected.insert(index, created);
    QCOMPARE(manager.model().group(group)->tabs, expected);
    QCOMPARE(manager.model().group(group)->activeTab, created);
    QVERIFY(manager.model().validate());
}
void TabCreationTest::explicitIndexOverridesBehaviorAndModelStillAppends()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto first = add(manager, window, "First"); const auto second = add(manager, window, "Second");
    const auto group = manager.model().groupForTab(first); QVERIFY(manager.activateTab(first));
    auto behavior = manager.behavior(); behavior.newTabPosition = NewTabPosition::Beginning; manager.setBehavior(behavior);
    const auto end = add(manager, window, "Explicit end", group, 2);
    QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{first, second, end}));
    const auto front = add(manager, window, "Explicit front", group, 0);
    QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{front, first, second, end}));
    LayoutModel model; const auto root = model.createWindow();
    const auto a = model.addTab(root, "A"); const auto b = model.addTab(root, "B");
    QVERIFY(model.activateTab(a)); const auto c = model.addTab(root, "C");
    QCOMPARE(model.group(model.groupForTab(a))->tabs, (QVector<TabId>{a, b, c}));
    const auto inserted = model.addTab(root, "Inserted", model.groupForTab(a), 1);
    QCOMPARE(model.group(model.groupForTab(a))->tabs, (QVector<TabId>{a, inserted, b, c}));
    const auto before = model.toJson(); QVERIFY(model.addTab(root, "Invalid", {}, 999).isNull()); QCOMPARE(model.toJson(), before);
}
void TabCreationTest::invalidInsertionLeavesTheLayoutUnchanged()
{
    WindowManager manager; const auto window = manager.createWindow(); add(manager, window, "First");
    const auto other = manager.createWindow(); const auto foreign = add(manager, other, "Foreign");
    const auto before = manager.saveLayout();
    for (const int index : {-2, 999}) {
        QVERIFY(add(manager, window, "Invalid", {}, index).isNull());
        QCOMPARE(manager.saveLayout(), before);
    }
    QVERIFY(add(manager, window, "Foreign", manager.model().groupForTab(foreign)).isNull());
    QCOMPARE(manager.saveLayout(), before);
    auto behavior = manager.behavior(); behavior.newTabPosition = NewTabPosition(99); manager.setBehavior(behavior);
    QCOMPARE(manager.behavior().newTabPosition, NewTabPosition::AfterActive);
}

void TabCreationTest::settingRoundTripsAndOmissionDefaultsToAfterActive()
{
    WindowManager manager; const auto window = manager.createWindow(); add(manager, window, "Saved");
    auto behavior = manager.behavior(); behavior.newTabPosition = NewTabPosition::BeforeActive; manager.setBehavior(behavior);
    auto snapshot = manager.saveLayout();
    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot)); QCOMPARE(restored.behavior().newTabPosition, NewTabPosition::BeforeActive);
    for (const auto& wrong : {QJsonValue(-1), QJsonValue(4), QJsonValue(1.5), QJsonValue(true), QJsonValue("after"), QJsonValue(QJsonValue::Null)}) {
        auto malformed = snapshot; auto behaviorRecord = malformed.value("behavior").toObject();
        behaviorRecord.insert("newTabPosition", wrong); malformed.insert("behavior", behaviorRecord);
        QVERIFY(!restored.restoreLayout(malformed)); QCOMPARE(restored.behavior().newTabPosition, NewTabPosition::BeforeActive);
    }
    auto settings = snapshot.value("behavior").toObject(); settings.remove("newTabPosition"); snapshot.insert("behavior", settings);
    QVERIFY(restored.restoreLayout(snapshot)); QCOMPARE(restored.behavior().newTabPosition, NewTabPosition::AfterActive);
    const auto first = restored.context(window).tab; const auto second = add(restored, window, "Second");
    QVERIFY(restored.activateTab(first)); const auto inserted = add(restored, window, "After first");
    QCOMPARE(restored.model().group(restored.model().groupForTab(first))->tabs, (QVector<TabId>{first, inserted, second}));
}
// As from a list docked at an edge: into the centre, and there into the group
// used last.
void TabCreationTest::aTabOpenedFromAnEdgeGoesToTheCentre()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto list = add(manager, window, "List");
    QVERIFY(manager.moveTabToEdge(list, Edge::Left, true));
    QVERIFY(manager.activateTab(list));
    const auto first = add(manager, window, "First");
    const auto centre = manager.model().groupForTab(first);
    QCOMPARE(manager.model().centralGroups(window), QVector<GroupId>{centre});
    const auto second = manager.addTabToNewGroup(window, {"Second", "test.label", {}}, centre, Placement::Right);
    QVERIFY(manager.activateTab(first));
    QVERIFY(manager.activateTab(list));
    QCOMPARE(manager.model().groupForTab(add(manager, window, "Third")), centre);
    QVERIFY(manager.activateTab(second));
    QVERIFY(manager.activateTab(list));
    QCOMPARE(manager.model().groupForTab(add(manager, window, "Fourth")), manager.model().groupForTab(second));
    // Named, the group at the edge is as good as any.
    QCOMPARE(manager.model().groupForTab(add(manager, window, "Fifth", manager.model().groupForTab(list))),
             manager.model().groupForTab(list));
}
void TabCreationTest::catalogValidationIsAtomicAndDisabledCommandsDoNotCreate()
{
    WindowManager manager; const auto window = manager.createWindow(); const auto tab = add(manager, window, "Original");
    const auto group = manager.model().groupForTab(tab); QVector<CommandContext> received;
    registerCreation(manager, "test.new", received);
    int blockedExecutions = 0;
    manager.commands().add({"test.blocked", "Blocked", "Test", {}, [](const CommandContext&) { return false; },
        [&](const CommandContext&) { ++blockedExecutions; return true; }});
    QVERIFY(manager.setTabCreationCommands("test.new", {"", "test.new", "", "", "test.blocked", ""}));
    QVERIFY(!manager.setTabCreationCommands("missing", {})); QVERIFY(!manager.setTabCreationCommands("test.new", {"test.new", "test.new"}));
    QVERIFY(!manager.setTabCreationCommands("test.new", {"missing"}));
    const auto choices = describeTabCreationMenu(&manager, window, group);
    QStringList shown;
    for (const auto& choice : choices)
        if (choice.action.visible) shown << (choice.kind == MenuItemDescription::Kind::Separator ? QStringLiteral("-") : choice.id);
    QCOMPARE(shown, (QStringList{"test.new", "-", "test.blocked"}));
    QVERIFY(choices.at(1).action.enabled);
    QVERIFY(!choices.at(4).action.enabled);
    QVERIFY(manager.requestNewTab(window, group)); QCOMPARE(received.size(), 1);
    QVERIFY(!manager.requestNewTab(window, group, "test.blocked")); QCOMPARE(blockedExecutions, 0);
    QVERIFY(!manager.requestNewTab({}, group)); QVERIFY(!manager.requestNewTab(window, QUuid::createUuid()));
    QVERIFY(manager.setTabCreationCommands({}, {})); QVERIFY(!manager.requestNewTab(window, group));
}
void TabCreationTest::creationCanStartInAnEmptyWindow()
{
    WindowManager manager; const auto window = manager.createWindow(); QVector<CommandContext> received;
    registerCreation(manager, "test.new", received); QVERIFY(manager.setTabCreationCommands("test.new", {"test.new"}));
    QVERIFY(manager.model().orderedTabs(window).isEmpty()); QVERIFY(manager.requestNewTab(window));
    QCOMPARE(received.size(), 1); QCOMPARE(received.first().window, window);
    QVERIFY(received.first().group.isNull()); QVERIFY(received.first().tab.isNull()); QVERIFY(received.first().pane.isNull());
    const auto first = manager.context(window).tab; const auto group = manager.model().groupForTab(first);
    QVERIFY(!first.isNull()); QVERIFY(manager.requestNewTab(window));
    QCOMPARE(received.size(), 2); QCOMPARE(received.last().group, group); QCOMPARE(received.last().tab, first);
    QCOMPARE(manager.model().group(group)->tabs.size(), 2); QVERIFY(manager.model().validate());
}
void TabCreationTest::staleTargetFromEnabledCallbackCannotCreateElsewhere()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto original = add(manager, window, "Original"); const auto removed = add(manager, window, "Remove");
    QVERIFY(manager.moveTab(removed, manager.model().groupForTab(original), Placement::Right));
    const auto target = manager.model().groupForTab(removed); int executions = 0;
    manager.commands().add({"test.new", "New", "Test", {}, [&](const CommandContext&) { manager.closeTab(removed); return true; },
        [&](const CommandContext&) { ++executions; return true; }});
    QVERIFY(manager.setTabCreationCommands("test.new", {"test.new"}));
    QVERIFY(!manager.requestNewTab(window, target)); QCOMPARE(executions, 0);
    QVERIFY(!manager.model().group(target)); QVERIFY(manager.model().tab(original));
}
void TabCreationTest::executionMayDestroyManager()
{
    auto manager = std::make_unique<WindowManager>(); const auto window = manager->createWindow();
    const auto tab = add(*manager, window, "Original"); const auto group = manager->model().groupForTab(tab);
    manager->commands().add({"test.destroy", "Destroy", "Test", {}, {},
        [&](const CommandContext&) { manager.reset(); return true; }});
    QVERIFY(manager->setTabCreationCommands("test.destroy", {"test.destroy"}));
    QPointer<WindowManager> guard = manager.get(); auto* raw = manager.get();
    QVERIFY(!raw->requestNewTab(window, group)); QVERIFY(!guard);
}
QTEST_MAIN(TabCreationTest)
#include "tab_creation_test.moc"
