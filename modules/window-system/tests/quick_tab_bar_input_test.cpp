// SPDX-License-Identifier: MIT
// Quick tab-strip adapter: actual input and frame clock use the shared state.
// Dimensions: horizontal/right placement x click/key/close x timed activation;
// sticky close protection x shortcut/middle click.
// No static appearance checks.
#include "quick/tab_bar_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QContextMenuEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <algorithm>

using namespace window_system;
using namespace window_system::quick;

class QuickTabBarInputTest final : public QObject {
    Q_OBJECT
private slots:
    void stickyTabsSurviveRangeClosesAndUnpinFromTheirQuickAction()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        auto behavior = manager.behavior();
        behavior.newTabPosition = NewTabPosition::Beginning;
        manager.setBehavior(behavior);
        const auto window = manager.createWindow();
        QVector<TabId> tabs;
        for (const auto* name : {"A", "B", "C", "D"}) tabs << manager.addTab(window, {QString::fromLatin1(name)});
        const auto group = manager.model().groupForTab(tabs[0]);
        const auto contextFor = [&](TabId tab) {
            auto context = manager.context(window);
            context.tab = tab;
            context.group = manager.model().groupForTab(tab);
            context.pane = manager.model().tab(tab)->activePane;
            return context;
        };
        auto context = contextFor(tabs[2]);
        QVERIFY(manager.commands().find("tab.stick")->enabled(context));
        QVERIFY(!manager.commands().find("tab.unstick")->enabled(context));
        QVERIFY(manager.executeInContext("tab.stick", context));
        QVERIFY(manager.isTabSticky(tabs[2]));
        QCOMPARE(manager.model().group(group)->tabs.first(), tabs[2]);
        QVERIFY(!manager.commands().find("tab.stick")->enabled(context));
        QVERIFY(manager.commands().find("tab.unstick")->enabled(context));
        const auto created = manager.addTab(window, {QStringLiteral("E")});
        QCOMPARE(manager.model().group(group)->tabs.indexOf(created), 1);
        context = contextFor(tabs[0]);
        QVERIFY(manager.executeInContext("workspace.closeTabs.others", context));
        QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{tabs[2], tabs[0]}));
        QVERIFY(manager.executeInContext("workspace.closeTabs.all", context));
        QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{tabs[2]}));
        QVERIFY(!manager.commands().find("workspace.closeTabs.all")->enabled(contextFor(tabs[2])));
        const auto restoredTab = manager.addTab(window, {QStringLiteral("F")});
        QTRY_VERIFY(workspace.window(window));
        WindowManager restored(WindowManager::Presentation::External);
        QuickWorkspace restoredWorkspace(restored);
        restoredWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        QVERIFY(restored.restoreLayout(manager.saveLayout()));
        QVERIFY(restored.isTabSticky(tabs[2]));
        QCOMPARE(restored.model().group(group)->tabs, (QVector<TabId>{tabs[2], restoredTab}));
        auto* view = workspace.window(window);
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>();
        QVERIFY(dock && dock->group(group));
        auto* bar = dock->group(group)->tabBar();
        auto& controller = bar->controller();
        QCOMPARE(controller.tabData(0).toUuid(), tabs[2]);
        const auto action = bar->mapToScene(controller.actionRect(0).center()).toPoint();
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, action);
        QTRY_VERIFY(!manager.isTabSticky(tabs[2]));
        QVERIFY(manager.model().tab(tabs[2]));
        QVERIFY(manager.model().validate());
    }

    void inputsAndFramesDriveTheSharedController_data()
    {
        QTest::addColumn<bool>("vertical");
        QTest::newRow("horizontal") << false;
        QTest::newRow("right") << true;
    }

    void inputsAndFramesDriveTheSharedController()
    {
        QFETCH(bool, vertical);
        QQuickWindow window;
        auto format = window.format(); format.setSamples(4); window.setFormat(format);
        window.resize(600, 420);
        auto* bar = new TabBarItem(defaultTheme(), window.contentItem());
        bar->setAnimationPolicy(false);
        auto& controller = bar->controller();
        controller.setAppearance({}, vertical ? TabBarPlacement::Right : TabBarPlacement::Top);
        controller.setAvailableSize(vertical ? QSize(200, 420) : QSize(600, 420));
        for (int index = 0; index < 3; ++index) {
            const auto tab = controller.addTab({}, QStringLiteral("Workspace %1").arg(index));
            controller.setTabData(tab, QUuid::createUuid());
        }
        bar->setSize(controller.displaySize(controller.availableSize()));
        bar->synchronize();
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(bar->renderingAccepted());
        QSignalSpy activated(bar, &TabBarItem::currentChanged);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, controller.titleRect(1).center());
        QCOMPARE(controller.currentIndex(), 1);
        QVERIFY(!activated.isEmpty());
        int menus = 0;
        int expectedMenuTab = 0;
        connect(bar, &TabBarItem::contextMenuRequested, &window, [&](int tab, int folder, QPoint) {
            QCOMPARE(tab, expectedMenuTab); QCOMPARE(folder, -1); ++menus;
        });
        bar->setPosition({45, 60});
        const QPoint point = controller.titleRect(0).center();
        QContextMenuEvent menu(QContextMenuEvent::Mouse, bar->mapToScene(point).toPoint(), bar->mapToGlobal(point).toPoint());
        QCoreApplication::sendEvent(&window, &menu);
        QVERIFY(menu.isAccepted());
        QCOMPARE(menus, 1);
        QCOMPARE(controller.currentIndex(), 1);
        bar->setPopupOpen(false);
        bar->forceActiveFocus();
        expectedMenuTab = 1;
        QContextMenuEvent keyboardMenu(QContextMenuEvent::Keyboard, {}, {});
        QCoreApplication::sendEvent(&window, &keyboardMenu);
        QCOMPARE(menus, 2);
        QCOMPARE(controller.currentIndex(), 1);
        bar->setPopupOpen(false);
        bar->setPosition({});
        bar->forceActiveFocus();
        QTest::keyClick(&window, vertical ? Qt::Key_Down : Qt::Key_Right);
        QCOMPARE(controller.currentIndex(), 2);
        connect(bar, &TabBarItem::actionRequested, &window, [&](TabPointerDecision decision) {
            if (decision.action != TabPointerDecision::Action::CloseTab) return;
            controller.removeTab(decision.index); bar->synchronize();
        });
        QTest::mouseClick(&window, Qt::MiddleButton, Qt::NoModifier, controller.titleRect(0).center());
        QCOMPARE(controller.count(), 2);
        bar->setAnimationPolicy(true);
        controller.setCurrentIndex(0);
        bar->synchronize();
        QTRY_VERIFY(!controller.needsFrame());
        QVERIFY(bar->renderingAccepted());
        QPointer<TabBarItem> lifetime = bar;
        connect(bar, &TabBarItem::currentChanged, &window, [bar] { delete bar; });
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, controller.titleRect(1).center());
        QVERIFY(lifetime.isNull());
    }

    // Dragging the strip's scrollbar scrolls it and selects nothing; a
    // hidden strip takes no wheel.
    void scrollbarDragScrollsWithoutSelecting()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Scrollbar"), QSize(380, 240)});
        QVector<TabId> tabs;
        for (int index = 0; index < 12; ++index) tabs << manager.addTab(window, {QString("Long tab %1").arg(index)});
        QVERIFY(manager.activateTab(tabs.first()));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>(); QVERIFY(dock);
        auto* group = dock->group(manager.model().groupForTab(tabs.first())); QVERIFY(group);
        auto* bar = group->tabBar();
        const auto& strip = bar->controller();
        QTRY_VERIFY(strip.maximumScrollOffset() > 0);
        bar->edit([&] { bar->controller().setScrollOffset(std::min(40, strip.maximumScrollOffset())); });
        QTRY_VERIFY(!strip.scrollbarHitRect().isEmpty());
        const int before = strip.scrollOffset();
        const auto point = bar->mapToScene(QPointF(strip.scrollbarHitRect().center())).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseMove(view, point + QPoint(60, 0));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, point + QPoint(60, 0));
        QTRY_VERIFY(strip.scrollOffset() > before);
        QCOMPARE(strip.tabData(strip.currentIndex()).toUuid(), tabs.first());
        QCOMPARE(manager.context(window).tab, tabs.first());
        QVERIFY(manager.setTabBarsVisible(window, false));
        QTRY_VERIFY(group->stripRectGlobal().isEmpty());
        QVERIFY(!group->scrollStripAt(view->mapToGlobal(point), QPoint(0, -120), false));
    }

    // A tab's close target closes it without selecting it first.
    void leftClickOnTheCloseTargetClosesWithoutSelecting()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto keep = manager.addTab(window, {QStringLiteral("Keep")});
        const auto closing = manager.addTab(window, {QStringLiteral("MMMM")});
        QVERIFY(manager.activateTab(keep));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>(); QVERIFY(dock);
        auto* bar = dock->group(manager.model().groupForTab(keep))->tabBar();
        const auto& strip = bar->controller();
        QTRY_VERIFY(strip.labelContent(1) && !strip.labelContent(1)->icon.isNull());
        // The closed tab is never made current while it exists; rebuilding
        // the strip afterwards passes through its entries unseen.
        QVector<TabId> selected;
        connect(bar, &TabBarItem::currentChanged, this, [&](int index) {
            if (index >= 0 && manager.model().tab(closing)) selected << strip.tabData(index).toUuid();
        });
        QTest::mouseMove(view, bar->mapToScene(QPointF(strip.tabRect(1).center())).toPoint());
        QTRY_VERIFY(!strip.actionRect(1).isEmpty());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, bar->mapToScene(QPointF(strip.actionRect(1).center())).toPoint());
        QTRY_VERIFY(!manager.model().tab(closing));
        QVERIFY(!selected.contains(closing));
        QCOMPARE(manager.context(window).tab, keep);
    }

    // The sticky close protection setting decides which inputs a sticky tab
    // ignores: the close-tab and close-pane shortcuts (the tab's only pane)
    // keep it and show the first regular tab instead, and a middle click
    // leaves it. Regular tabs still close by shortcut, and commands close
    // sticky tabs whatever the setting.
    void stickyCloseProtectionFollowsTheSetting_data()
    {
        QTest::addColumn<StickyTabCloseGuard>("guard");
        QTest::newRow("keyboardAndMouse") << StickyTabCloseGuard::KeyboardAndMouse;
        QTest::newRow("keyboard") << StickyTabCloseGuard::Keyboard;
        QTest::newRow("mouse") << StickyTabCloseGuard::Mouse;
        QTest::newRow("never") << StickyTabCloseGuard::Never;
    }
    void stickyCloseProtectionFollowsTheSetting()
    {
        QFETCH(StickyTabCloseGuard, guard);
        const bool keyboard = guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Keyboard;
        const bool mouse = guard == StickyTabCloseGuard::KeyboardAndMouse || guard == StickyTabCloseGuard::Mouse;
        WindowManager manager(WindowManager::Presentation::External);
        auto appearance = manager.tabAppearance(); appearance.preventStickyClose = guard;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Close protection"), QSize(900, 400)});
        QVector<TabId> ids;
        for (int index = 0; index < 5; ++index) ids << manager.addTab(window, {QStringLiteral("Tab %1").arg(index)});
        for (const int index : {0, 1, 2}) QVERIFY(manager.setTabSticky(ids[index], true)); // [0 1 2 | 3 4]
        const auto group = manager.model().groupForTab(ids[0]);
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        const auto press = [&](int index, Qt::KeyboardModifiers modifiers) {
            QVERIFY(manager.focusPane(ids[index], manager.model().tab(ids[index])->activePane));
            QTest::keyClick(view, Qt::Key_W, modifiers);
        };
        press(0, Qt::ControlModifier);
        QCOMPARE(bool(manager.model().tab(ids[0])), keyboard);
        if (keyboard) QCOMPARE(manager.model().group(group)->activeTab, ids[3]);
        press(1, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(bool(manager.model().tab(ids[1])), keyboard);

        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>(); QVERIFY(dock);
        QPointer<TabBarItem> bar = dock->group(group)->tabBar();
        QTRY_COMPARE(bar->controller().count(), int(manager.model().group(group)->tabs.size()));
        const int middle = int(manager.model().group(group)->tabs.indexOf(ids[2]));
        QTest::mouseClick(view, Qt::MiddleButton, Qt::NoModifier,
            bar->mapToScene(QPointF(bar->controller().tabRect(middle).center())).toPoint());
        QTRY_COMPARE(bool(manager.model().tab(ids[2])), mouse);

        press(3, Qt::ControlModifier);
        QVERIFY(!manager.model().tab(ids[3]));
        for (const auto tab : {ids[0], ids[1], ids[2]}) if (manager.model().tab(tab)) {
            auto context = manager.context(window); context.group = group; context.tab = tab;
            context.pane = manager.model().tab(tab)->activePane;
            QVERIFY(manager.executeInContext(QStringLiteral("workspace.closeTab"), context));
            QVERIFY(!manager.model().tab(tab));
        }
    }

    // A protected sticky tab's close shortcut shows the first regular tab of
    // another group when its own has none; with no regular tab anywhere, it
    // changes nothing.
    void aBlockedCloseShortcutShowsAnotherGroupsTab()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Close protection groups"), QSize(900, 400)});
        const auto sticky = manager.addTab(window, {QStringLiteral("Sticky")});
        const auto other = manager.addTab(window, {QStringLiteral("Other")});
        QVERIFY(manager.setTabSticky(sticky, true));
        QVERIFY(manager.moveTab(other, manager.model().groupForTab(sticky), Placement::Right));
        QVERIFY(manager.model().groupForTab(other) != manager.model().groupForTab(sticky));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        QVERIFY(manager.focusPane(sticky, manager.model().tab(sticky)->activePane));
        QCOMPARE(manager.context(window).tab, sticky);
        QTest::keyClick(view, Qt::Key_W, Qt::ControlModifier);
        QVERIFY(manager.model().tab(sticky));
        QCOMPARE(manager.context(window).tab, other);
        QVERIFY(manager.setTabSticky(other, true));
        QVERIFY(manager.focusPane(sticky, manager.model().tab(sticky)->activePane));
        QTest::keyClick(view, Qt::Key_W, Qt::ControlModifier);
        QVERIFY(manager.model().tab(sticky)); QVERIFY(manager.model().tab(other));
        QCOMPARE(manager.context(window).tab, sticky);
    }
};

QTEST_MAIN(QuickTabBarInputTest)
#include "quick_tab_bar_input_test.moc"
