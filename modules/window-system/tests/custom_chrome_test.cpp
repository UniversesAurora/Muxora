// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick/button_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick_menu_test_support.hpp"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <memory>
#include <optional>

using namespace window_system;
using namespace quick_menu_test;

namespace {
// A manager presented by a Quick workspace whose tabs hold empty items.
struct QuickFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    QuickFixture() { workspace->setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; }); }
    ~QuickFixture() { workspace.reset(); }
};
quick::CommandStripItem *stripItem(QQuickWindow *view, const QString &id) {
    if (!view) return nullptr;
    for (auto *item : view->contentItem()->findChildren<quick::CommandStripItem *>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}
QList<quick::ButtonItem *> toolbarButtons(QQuickWindow *view, const QString &id) {
    QList<quick::ButtonItem *> result;
    if (auto *strip = stripItem(view, id))
        for (auto *button : strip->findChildren<quick::ButtonItem *>())
            if (!button->property("commandId").toString().isEmpty()) result.append(button);
    return result;
}
// Whether the strip shows its options button; none without the strip.
std::optional<bool> optionsShown(QuickWorkspace &workspace, WindowId window, const QString &id) {
    auto *strip = stripItem(workspace.window(window), id);
    auto *more = strip ? strip->findChild<QQuickItem *>(QStringLiteral("StripOverflowButton")) : nullptr;
    return more ? std::optional<bool>(more->isVisible()) : std::nullopt;
}
QQuickItem *statusItem(QuickWorkspace &workspace, WindowId window) {
    auto *view = workspace.window(window);
    return view ? view->contentItem()->findChild<QQuickItem *>(QStringLiteral("CustomStatusItem")) : nullptr;
}
void addCommand(WindowManager &manager, const QString &id, std::function<bool(const CommandContext &)> run) {
    QVERIFY(manager.commands().add({id,
                                    QStringLiteral("Custom action"),
                                    QStringLiteral("tools"),
                                    {},
                                    {},
                                    std::move(run),
                                    {QStringLiteral("tools"), QStringLiteral("Extensions")}}));
}
} // namespace

class CustomChromeTest final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void registryNotificationsAndRemovalKeepRunningCallbacksAlive();
    void registryCanBeDestroyedByTheRegistrationObserver();
    void toolbarsUseCommandsAndRetainIndependentWindowLayouts();
    void lockedOptionsPreferenceUpdatesEveryWindowAndRestoresStrictly();
    void toolbarsSurviveKindChangesAndReleaseEveryPresentation();
    void dynamicDefinitionsRejectInvalidAndReservedIds();
    void removedProviderIdsDoNotAccumulateInSavedProfiles();
    void statusItemsUpdateInPlaceAndParticipateInVisibilityAndRestore();
    void renamingPreservesContentAndTheFactoryDescriptor();
};

void CustomChromeTest::lockedOptionsPreferenceUpdatesEveryWindowAndRestoresStrictly() {
    QuickFixture f;
    addCommand(*f.manager, "custom.execute", [](const CommandContext &) { return true; });
    QVERIFY(f.manager->registerToolbar({"custom.tools", "Tools", {"custom.execute"}}));
    const auto first = f.manager->createWindow();
    const auto second = f.manager->createWindow(WindowKind::Floating, {}, first);
    f.manager->addTab(first, {"Main", "label", {}});
    f.manager->addTab(second, {"Float", "label", {}});
    QVERIFY(!f.manager->behavior().hideToolbarOptionsWhenLocked);
    for (auto id : {first, second}) QTRY_COMPARE(optionsShown(*f.workspace, id, "custom.tools"), std::optional<bool>(true));
    auto behavior = f.manager->behavior(); behavior.hideToolbarOptionsWhenLocked = true;
    f.manager->setBehavior(behavior);
    for (auto id : {first, second}) QTRY_COMPARE(optionsShown(*f.workspace, id, "custom.tools"), std::optional<bool>(false));
    const auto third = f.manager->createWindow();
    QTRY_COMPARE(optionsShown(*f.workspace, third, "custom.tools"), std::optional<bool>(false));
    const auto snapshot = f.manager->saveLayout();
    QVERIFY(snapshot.value("behavior").toObject().value("hideToolbarOptionsWhenLocked").toBool());
    QuickFixture restored;
    addCommand(*restored.manager, "custom.execute", [](const CommandContext &) { return true; });
    QVERIFY(restored.manager->registerToolbar({"custom.tools", "Tools", {"custom.execute"}}));
    QVERIFY(restored.manager->restoreLayout(snapshot)); QVERIFY(restored.manager->behavior().hideToolbarOptionsWhenLocked);
    for (auto id : restored.manager->model().windowOrder())
        QTRY_COMPARE(optionsShown(*restored.workspace, id, "custom.tools"), std::optional<bool>(false));
    auto invalid = snapshot; auto settings = invalid.value("behavior").toObject();
    settings.insert("hideToolbarOptionsWhenLocked", "true"); invalid.insert("behavior", settings);
    const auto before = restored.manager->saveLayout(); QVERIFY(!restored.manager->restoreLayout(invalid));
    QCOMPARE(restored.manager->saveLayout(), before);
}

void CustomChromeTest::registryNotificationsAndRemovalKeepRunningCallbacksAlive() {
    CommandRegistry registry;
    int changes = 0, calls = 0;
    int bindingChanges = 0;
    registry.setCatalogChangedHandler([&] { ++changes; });
    registry.setBindingsChangedHandler([&] { ++bindingChanges; });
    QVERIFY(registry.add({"custom.selfRemove", "Remove", {}, {}, {}, [&](const CommandContext &) {
                              ++calls;
                              return registry.remove("custom.selfRemove");
                          }}));
    QCOMPARE(changes, 1);
    QVERIFY(registry.execute("custom.selfRemove", {}));
    QCOMPARE(calls, 1);
    QCOMPARE(changes, 2);
    QVERIFY(!registry.find("custom.selfRemove"));
    QVERIFY(!registry.execute("custom.selfRemove", {}));
    QVERIFY(!registry.remove("custom.selfRemove"));
    QVERIFY(!registry.remove("runCommands"));
    QCOMPARE(changes, 2);
    QVERIFY(registry.find("runCommands"));
    QCOMPARE(bindingChanges, 0);
}

void CustomChromeTest::registryCanBeDestroyedByTheRegistrationObserver() {
    auto registry = std::make_unique<CommandRegistry>();
    registry->setCatalogChangedHandler([&] { registry.reset(); });
    QVERIFY(!registry->add(
        {"destroy.owner", "Destroy", {}, {}, {}, [](const CommandContext &) { return true; }}));
    QVERIFY(!registry);
    registry = std::make_unique<CommandRegistry>();
    QVERIFY(
        registry->add({"destroy.owner", "Destroy", {}, {}, {}, [](const CommandContext &) { return true; }}));
    registry->setCatalogChangedHandler([&] { registry.reset(); });
    QVERIFY(!registry->remove("destroy.owner"));
    QVERIFY(!registry);
}

void CustomChromeTest::toolbarsUseCommandsAndRetainIndependentWindowLayouts() {
    QuickFixture f;
    auto &manager = *f.manager;
    WindowId invokedWindow;
    addCommand(manager, "custom.execute", [&](const CommandContext &ctx) {
        invokedWindow = ctx.window;
        return true;
    });
    const auto first = manager.createWindow();
    QVERIFY(manager.registerToolbar({"custom.tools", "Tools", {"custom.execute"}}));
    const auto second = manager.createWindow();
    QCOMPARE(manager.toolbars().size(), 1);
    // The windows' toolbar hosts answer once they show.
    QTRY_COMPARE(toolbarButtons(f.workspace->window(second), "custom.tools").size(), 1);
    QTRY_COMPARE(toolbarButtons(f.workspace->window(first), "custom.tools").size(), 1);
    QVERIFY(manager.toolbarState(first, "custom.tools"));
    QVERIFY(manager.toolbarState(second, "custom.tools"));
    emit toolbarButtons(f.workspace->window(second), "custom.tools").first()->clicked();
    QTRY_COMPARE(invokedWindow, second);
    QVERIFY(
        manager.execute("window.toolbar.setVisible", {{"strip", "custom.tools"}, {"visible", false}}, first));
    QVERIFY(!manager.toolbarState(first, "custom.tools")->visible);
    QVERIFY(manager.toolbarState(second, "custom.tools")->visible);
    QTRY_VERIFY(!stripItem(f.workspace->window(first), "custom.tools")->isVisible());
    QVERIFY(stripItem(f.workspace->window(second), "custom.tools")->isVisible());
    QVERIFY(manager.execute("window.toolbar.setWidth", {{"strip", "custom.tools"}, {"width", 190}}, first));
    QCOMPARE(manager.toolbarState(first, "custom.tools")->width, 190);
    QVERIFY(manager.execute("window.toolbar.setItemVisible",
                            {{"strip", "custom.tools"}, {"item", "custom.execute"}, {"visible", false}},
                            first));
    QVERIFY(manager.toolbarState(first, "custom.tools")->hiddenItems.contains("custom.execute"));
    QVERIFY(manager.toolbarState(second, "custom.tools")->hiddenItems.isEmpty());
    QVERIFY(manager.moveToolbar(first, "custom.tools", ToolbarArea::Bottom, 0));
    QCOMPARE(manager.toolbarState(first, "custom.tools")->area, ToolbarArea::Bottom);
    QCOMPARE(manager.toolbarState(second, "custom.tools")->area, ToolbarArea::Top);
    QVERIFY(manager.setToolbarElastic(first, "custom.tools", true));
    QVERIFY(manager.toolbarState(first, "custom.tools")->elastic);
    QVERIFY(manager.execute("window.toggleStripsLock", {{"locked", false}}, first));
    QVERIFY(!manager.toolbarState(first, "custom.tools")->locked);
    QVERIFY(manager.toolbarState(second, "custom.tools")->locked);
    QVERIFY(!manager.setToolbarElastic(first, "title", false));
    QVERIFY(!manager.setToolbarElastic(first, "caption-controls", true));
    // The other window shows none of the first one's edits.
    auto *other = stripItem(f.workspace->window(second), "custom.tools");
    QTRY_COMPARE(toolbarButtons(f.workspace->window(second), "custom.tools").size(), 1);
    QVERIFY(other->isVisible());
    QVERIFY(toolbarButtons(f.workspace->window(second), "custom.tools").first()->isVisible());
}

void CustomChromeTest::toolbarsSurviveKindChangesAndReleaseEveryPresentation() {
    QuickFixture f;
    auto &manager = *f.manager;
    addCommand(manager, "custom.execute", [](const CommandContext &) { return true; });
    const auto owner = manager.createWindow();
    manager.addTab(owner, {"Owner", "label", {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, {"Content", "label", {}});
    const auto buttons = [&] { return f.workspace->window(floating)->contentItem()->findChildren<quick::ButtonItem *>().size(); };
    QTRY_VERIFY(f.workspace->window(floating));
    QCoreApplication::processEvents();
    const auto baseline = buttons();
    for (int iteration = 0; iteration < 50; ++iteration) {
        QVERIFY(
            manager.registerToolbar({"custom.tools", "Tools", {"custom.execute"}, ToolbarArea::Bottom, 0}));
        QTRY_COMPARE(toolbarButtons(f.workspace->window(floating), "custom.tools").size(), 1);
        QVERIFY(manager.promoteWindow(floating));
        QTRY_COMPARE(toolbarButtons(f.workspace->window(floating), "custom.tools").size(), 1);
        QVERIFY(manager.demoteWindow(floating, owner));
        QTRY_COMPARE(toolbarButtons(f.workspace->window(floating), "custom.tools").size(), 1);
        const QPointer<quick::ButtonItem> removed(toolbarButtons(f.workspace->window(floating), "custom.tools").first());
        QVERIFY(manager.removeToolbar("custom.tools"));
        QTRY_VERIFY(removed.isNull());
        QVERIFY(!manager.toolbarState(floating, "custom.tools"));
        QCOMPARE(toolbarButtons(f.workspace->window(floating), "custom.tools").size(), 0);
        QCOMPARE(buttons(), baseline);
    }
    QVERIFY(manager.toolbars().isEmpty());
}

void CustomChromeTest::dynamicDefinitionsRejectInvalidAndReservedIds() {
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    addCommand(manager, "custom.execute", [](const CommandContext &) { return true; });
    const auto window = manager.createWindow();
    QTRY_VERIFY(workspace.window(window));
    const auto before = manager.saveLayout();
    QVERIFY(!manager.registerToolbar({"title", "Reserved", {"custom.execute"}}));
    QVERIFY(!manager.registerToolbar({"bad id", "Invalid", {"custom.execute"}}));
    QVERIFY(!manager.registerToolbar({"missing", "Missing", {"not.registered"}}));
    QVERIFY(!manager.registerToolbar({"duplicates", "Duplicates", {"custom.execute", "custom.execute"}}));
    QVERIFY(!manager.registerToolbar({"huge.row", "Huge", {"custom.execute"}, ToolbarArea::Top, 100000}));
    QVERIFY(!manager.registerStatusItem({"message", "Reserved", {}}));
    QVERIFY(!manager.setToolbarWidth(window, "title", -2));
    QVERIFY(!manager.setToolbarVisible(window, "unknown", true));
    QVERIFY(!manager.removeToolbar("title"));
    QVERIFY(!manager.removeStatusItem("workspace"));
    QCOMPARE(manager.saveLayout(), before);
}

void CustomChromeTest::statusItemsUpdateInPlaceAndParticipateInVisibilityAndRestore() {
    QuickFixture f;
    auto &manager = *f.manager;
    const auto first = manager.createWindow();
    manager.addTab(first, {"Content", "label", {}});
    QVERIFY(manager.registerStatusItem({"custom.state", "Initial", "Description"}));
    const auto second = manager.createWindow();
    manager.addTab(second, {"Second", "label", {}});
    QTRY_VERIFY(statusItem(*f.workspace, first) && statusItem(*f.workspace, second));
    const QPointer<QQuickItem> label(statusItem(*f.workspace, first));
    const QPointer<QQuickItem> otherLabel(statusItem(*f.workspace, second));
    QCOMPARE(label->property("text").toString(), QStringLiteral("Initial"));
    QCOMPARE(label->property("toolTip").toString(), QStringLiteral("Description"));
    QVERIFY(manager.execute("window.statusItem.setText",
                            {{"item", "custom.state"}, {"text", "Updated"}, {"tooltip", "New tooltip"}},
                            first));
    QTRY_COMPARE(label->property("text").toString(), QStringLiteral("Updated"));
    QCOMPARE(statusItem(*f.workspace, first), label.data());
    QCOMPARE(label->property("toolTip").toString(), QStringLiteral("New tooltip"));
    QTRY_COMPARE(otherLabel->property("text").toString(), QStringLiteral("Updated"));
    QVERIFY(manager.execute("window.statusItem.setVisible", {{"item", "custom.state"}, {"visible", false}},
                            first));
    QTRY_VERIFY(!label->isVisible());
    QVERIFY(manager.statusItemVisible(second, "custom.state"));
    QVERIFY(otherLabel->isVisible());
    // The bar's menu lists the item, unchecked.
    auto *view = f.workspace->window(first);
    view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
    auto *bar = view->contentItem()->findChild<QQuickItem *>(QStringLiteral("StatusBar")); QVERIFY(bar);
    const auto point = bar->mapToScene(QPointF(4, bar->height() / 2)).toPoint();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
    QCoreApplication::sendEvent(view, &event);
    QTRY_VERIFY(popup(view));
    auto *menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
    QQuickItem *toggle = nullptr;
    QTRY_VERIFY((toggle = namedItem(menu->contentItem(), QStringLiteral("StatusItemToggle/custom.state"))));
    QVERIFY(!toggle->property("checked").toBool());
    QTest::keyClick(menu, Qt::Key_Escape);
    QTRY_VERIFY(!popup(view));
    const auto snapshot = manager.saveLayout();
    {
        QuickFixture withoutProvider;
        QVERIFY(withoutProvider.manager->restoreLayout(snapshot));
        QTRY_VERIFY(withoutProvider.workspace->window(first));
        QCoreApplication::processEvents();
        QVERIFY(!statusItem(*withoutProvider.workspace, first));
        QVERIFY(withoutProvider.manager->registerStatusItem({"custom.state", "Late provider", {}}));
        QTRY_VERIFY(statusItem(*withoutProvider.workspace, first));
        QVERIFY(!statusItem(*withoutProvider.workspace, first)->isVisible());
    }
    {
        QuickFixture restored;
        QVERIFY(restored.manager->registerStatusItem({"custom.state", "Restored", {}}));
        QVERIFY(restored.manager->restoreLayout(snapshot));
        QVERIFY(!restored.manager->statusItemVisible(first, "custom.state"));
        QTRY_VERIFY(statusItem(*restored.workspace, first));
        QVERIFY(!statusItem(*restored.workspace, first)->isVisible());
    }
    QVERIFY(manager.removeStatusItem("custom.state"));
    QTRY_VERIFY(label.isNull() && otherLabel.isNull());
    QVERIFY(!statusItem(*f.workspace, second));
    QVERIFY(!manager.statusItemIds().contains("custom.state"));
}

void CustomChromeTest::renamingPreservesContentAndTheFactoryDescriptor() {
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {"Old", "label", {{"value", 42}}});
    const auto pane = manager.model().tab(tab)->activePane;
    QTRY_VERIFY(workspace.content(pane));
    auto *content = workspace.content(pane);
    QVERIFY(manager.execute("tab.rename", {{"title", "Renamed"}}, window));
    QCOMPARE(manager.model().tab(tab)->title, QStringLiteral("Renamed"));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(workspace.content(pane), content);
    QCOMPARE(manager.tabOptions(tab).title, QStringLiteral("Renamed"));
    QCOMPARE(manager.tabOptions(tab).state.value("value").toInt(), 42);
    QVERIFY(manager.execute("window.setTitle", {{"title", "Custom window"}}, window));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QVERIFY(workspace.window(window)->title().contains("Custom window"));
    QCOMPARE(manager.saveLayout().value("windows").toArray().first().toObject().value("title").toString(),
             QStringLiteral("Custom window"));
    const auto before = manager.saveLayout();
    QVERIFY(!manager.renameTab(QUuid::createUuid(), QStringLiteral("Missing")));
    QCOMPARE(manager.saveLayout(), before);
}

void CustomChromeTest::removedProviderIdsDoNotAccumulateInSavedProfiles() {
    QuickFixture f;
    auto &manager = *f.manager;
    addCommand(manager, "custom.execute", [](const CommandContext &) { return true; });
    const auto window = manager.createWindow();
    manager.addTab(window, {"Content", "label", {}});
    QTRY_VERIFY(f.workspace->window(window));
    for (int iteration = 0; iteration < 50; ++iteration) {
        const auto id = QStringLiteral("temporary.toolbar.%1.end").arg(iteration);
        QVERIFY(manager.registerToolbar({id, "Temporary", {"custom.execute"}, ToolbarArea::Bottom, 0}));
        QTRY_VERIFY(stripItem(f.workspace->window(window), id));
        QVERIFY(manager.setToolbarWidth(window, id, 180));
        QVERIFY(manager.removeToolbar(id));
        const auto json = QJsonDocument(manager.saveLayout()).toJson(QJsonDocument::Compact);
        QVERIFY2(!json.contains(id.toUtf8()), qPrintable(id));
        QVERIFY(manager.toolbars().isEmpty());
        QTRY_VERIFY(!stripItem(f.workspace->window(window), id));
        QVERIFY(toolbarButtons(f.workspace->window(window), id).isEmpty());
    }
}

QTEST_MAIN(CustomChromeTest)
#include "custom_chrome_test.moc"
