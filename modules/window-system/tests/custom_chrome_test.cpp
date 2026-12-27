// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick_toolbar_test_support.hpp"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>
#include <optional>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {
// A manager presented by a Quick workspace whose tabs hold empty items.
struct QuickFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    QuickFixture() { workspace->setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; }); }
    ~QuickFixture() { workspace.reset(); }
};
QQuickItem *statusItem(QuickWorkspace &workspace, WindowId window,
                       const QString &id = QStringLiteral("custom.state")) {
    auto *strip = stripItem(workspace.window(window), QStringLiteral("status"));
    return strip ? namedItem(strip, QStringLiteral("StatusPart/") + id) : nullptr;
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
    void toolbarsUseCommandsAndRetainIndependentWindowLayouts();
    void toolbarsSurviveKindChangesAndReleaseEveryPresentation();
    void dynamicDefinitionsRejectInvalidAndReservedIds();
    void statusItemsUpdateInPlaceAndParticipateInVisibilityAndRestore();
    void renamingPreservesContentAndTheFactoryDescriptor();
};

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
    QTRY_VERIFY(toolButton(f.workspace->window(second), "custom.tools", "custom.execute"));
    QTRY_VERIFY(toolButton(f.workspace->window(first), "custom.tools", "custom.execute"));
    QVERIFY(manager.toolbarState(first, "custom.tools"));
    QVERIFY(manager.toolbarState(second, "custom.tools"));
    auto *view = f.workspace->window(second);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QVERIFY(comesToRest(stripItem(view, "custom.tools")));
    click(view, toolButton(view, "custom.tools", "custom.execute"));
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
    QVERIFY(manager.execute("window.toggleStripsLock", {{"locked", true}}, first));
    QVERIFY(manager.toolbarState(first, "custom.tools")->locked);
    QVERIFY(!manager.toolbarState(second, "custom.tools")->locked);
    // The other window shows none of the first one's edits.
    auto *other = stripItem(f.workspace->window(second), "custom.tools");
    QTRY_VERIFY(toolButton(f.workspace->window(second), "custom.tools", "custom.execute"));
    QVERIFY(other->isVisible());
    QVERIFY(toolButton(f.workspace->window(second), "custom.tools", "custom.execute")->isVisible());
}

void CustomChromeTest::toolbarsSurviveKindChangesAndReleaseEveryPresentation() {
    QuickFixture f;
    auto &manager = *f.manager;
    addCommand(manager, "custom.execute", [](const CommandContext &) { return true; });
    const auto owner = manager.createWindow();
    manager.addTab(owner, {"Owner", "label", {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, {"Content", "label", {}});
    const auto strips = [&] { return f.workspace->window(floating)->contentItem()->findChildren<StripItem *>().size(); };
    QTRY_VERIFY(f.workspace->window(floating));
    QCoreApplication::processEvents();
    const auto baseline = strips();
    // A floating window starts without it.
    for (int iteration = 0; iteration < 3; ++iteration) {
        QVERIFY(
            manager.registerToolbar({"custom.tools", "Tools", {"custom.execute"}, ToolbarArea::Bottom, 0}));
        QVERIFY(manager.promoteWindow(floating));
        QTRY_VERIFY(toolButton(f.workspace->window(floating), "custom.tools", "custom.execute"));
        QVERIFY(manager.demoteWindow(floating, owner));
        QTRY_VERIFY(!stripItem(f.workspace->window(floating), "custom.tools")->shown());
        QVERIFY(manager.setToolbarVisible(floating, "custom.tools", true));
        QTRY_VERIFY(toolButton(f.workspace->window(floating), "custom.tools", "custom.execute"));
        QVERIFY(manager.promoteWindow(floating));
        QTRY_VERIFY(toolButton(f.workspace->window(floating), "custom.tools", "custom.execute"));
        QVERIFY(manager.setToolbarWidth(floating, "custom.tools", 180));
        const QPointer<QQuickItem> removed(toolButton(f.workspace->window(floating), "custom.tools", "custom.execute"));
        QVERIFY(manager.removeToolbar("custom.tools"));
        QTRY_VERIFY(removed.isNull());
        QVERIFY(!manager.toolbarState(floating, "custom.tools"));
        QVERIFY(manager.demoteWindow(floating, owner));
        QTRY_COMPARE(strips(), baseline);
        QVERIFY(!QJsonDocument(manager.saveLayout()).toJson(QJsonDocument::Compact).contains("custom.tools"));
    }
    QVERIFY(manager.toolbars().isEmpty());
}

void CustomChromeTest::dynamicDefinitionsRejectInvalidAndReservedIds() {
    WindowManager manager;
    QuickWorkspace workspace(manager);
    addCommand(manager, "custom.execute", [](const CommandContext &) { return true; });
    const auto window = manager.createWindow();
    QTRY_VERIFY(workspace.window(window));
    const auto before = manager.saveLayout();
    QVERIFY(!manager.registerToolbar({"title", "Reserved", {"custom.execute"}}));
    QVERIFY(!manager.registerToolbar({"status", "Reserved", {"custom.execute"}}));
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
    QCOMPARE(label->property("tip").toString(), QStringLiteral("Description"));
    QVERIFY(manager.execute("window.statusItem.setText",
                            {{"item", "custom.state"}, {"text", "Updated"}, {"tooltip", "New tooltip"}},
                            first));
    QTRY_COMPARE(label->property("text").toString(), QStringLiteral("Updated"));
    QCOMPARE(statusItem(*f.workspace, first), label.data());
    QCOMPARE(label->property("tip").toString(), QStringLiteral("New tooltip"));
    QTRY_COMPARE(otherLabel->property("text").toString(), QStringLiteral("Updated"));
    QVERIFY(manager.execute("window.statusItem.setVisible", {{"item", "custom.state"}, {"visible", false}},
                            first));
    QTRY_VERIFY(!statusItem(*f.workspace, first));
    QVERIFY(manager.statusItemVisible(second, "custom.state"));
    QVERIFY(otherLabel && otherLabel->isVisible());
    // The strip's "Items shown" submenu lists the item, unchecked.
    auto *view = f.workspace->window(first);
    view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
    QTRY_VERIFY(stripItem(view, QStringLiteral("status")));
    QVERIFY(comesToRest(stripItem(view, QStringLiteral("status"))));
    askForMenu(view, middleOf(stripItem(view, QStringLiteral("status"))));
    choose(view, QStringLiteral("StatusItemsMenu"));
    QQuickItem *toggle = nullptr;
    QTRY_VERIFY((toggle = dropRow(view, QStringLiteral("StatusItemToggle/custom.state"))));
    QVERIFY(!toggle->property("checked").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!dropRow(view, QStringLiteral("StatusItemsMenu")));
    const auto snapshot = manager.saveLayout();
    {
        QuickFixture withoutProvider;
        QVERIFY(withoutProvider.manager->restoreLayout(snapshot));
        QTRY_VERIFY(withoutProvider.workspace->window(first) && withoutProvider.workspace->window(second));
        QCoreApplication::processEvents();
        QVERIFY(!statusItem(*withoutProvider.workspace, first));
        QVERIFY(!statusItem(*withoutProvider.workspace, second));
        QVERIFY(withoutProvider.manager->registerStatusItem({"custom.state", "Late provider", {}}));
        QTRY_VERIFY(statusItem(*withoutProvider.workspace, second));
        QVERIFY(!statusItem(*withoutProvider.workspace, first));
    }
    {
        QuickFixture restored;
        QVERIFY(restored.manager->registerStatusItem({"custom.state", "Restored", {}}));
        QVERIFY(restored.manager->restoreLayout(snapshot));
        QVERIFY(!restored.manager->statusItemVisible(first, "custom.state"));
        QTRY_VERIFY(statusItem(*restored.workspace, second));
        QVERIFY(!statusItem(*restored.workspace, first));
    }
    QVERIFY(manager.removeStatusItem("custom.state"));
    QTRY_VERIFY(!statusItem(*f.workspace, second));
    QTRY_VERIFY(otherLabel.isNull());
    QVERIFY(!manager.statusItemIds().contains("custom.state"));
}

void CustomChromeTest::renamingPreservesContentAndTheFactoryDescriptor() {
    WindowManager manager;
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

WINDOW_SYSTEM_TEST_MAIN(CustomChromeTest, "custom-chrome", Gui)
#include "custom_chrome_test.moc"
