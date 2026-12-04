// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "commands/menu_description.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/window_drag_area_item.hpp"
#include "quick_menu_test_support.hpp"
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <memory>
#include <optional>

using namespace window_system;
using namespace quick_menu_test;

namespace {
std::optional<MenuItemDescription> find(const QVector<MenuItemDescription>& items, const QString& id)
{
    for (const auto& item : items) {
        if (item.id == id && item.action.visible) return item;
        if (auto found = find(item.children, id)) return found;
    }
    return std::nullopt;
}
// A workspace showing one window, with the window active.
struct Shown {
    WindowManager manager{WindowManager::Presentation::External};
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(manager);
    WindowId window = manager.createWindow();
    Shown() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    QQuickWindow* show()
    {
        if (!QTest::qWaitFor([&] { return workspace->window(window) != nullptr; })) return nullptr;
        auto* view = workspace->window(window);
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) ? view : nullptr;
    }
    quick::DockSurfaceItem* dock() { return workspace->window(window)->contentItem()->findChild<quick::DockSurfaceItem*>(); }
    quick::PopupMenu* menu() { return dock()->findChild<quick::PopupMenu*>(); }
};
void click(QQuickWindow* menu, const QString& id)
{
    auto* row = namedItem(menu->contentItem(), id);
    QVERIFY(row);
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, row->mapToScene(row->boundingRect().center()).toPoint());
}
}

class ExtensionApiTest final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void componentCommandsContributeToMatchingContextMenus();
    void contextActionsExecuteOnceAfterTheirMenuIsDeleted();
    void closedContextTargetsCannotAffectAnotherTab();
    void bindingBatchesExposeOnlyTheCommittedState();
    void toolbarWindowMenuActionsExecuteOnlyOnce();
    void commandStateCallbacksMayDestroyTheWindowHost();
    void catalogRegistrationDefersEnabledCallbacksAndCoalescesRefresh();
};

// A contribution shows in the menus of its target and content type, under
// its path, and runs once from the pane's menu.
void ExtensionApiTest::componentCommandsContributeToMatchingContextMenus() {
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {"Files", "test.files", {}});
    int calls = 0;
    Command action{"component.transfer", "Transfer", "Tools", {}, {}, [&](const CommandContext &) {
                       ++calls;
                       return true;
                   }};
    action.contextMenus = {{ContextMenuTarget::Pane, {"Transfer"}, "test.files", 10},
                           {ContextMenuTarget::Group, {"Component"}, {}, 20}};
    QVERIFY(manager.commands().add(action));
    const auto menu = [&](CommandMenuSurface surface) { return describeContextMenu(surface, &manager, manager.context(s.window)); };
    const auto pane = menu(CommandMenuSurface::Pane);
    QVERIFY(find(pane, "component.transfer"));
    QVERIFY(std::any_of(pane.cbegin(), pane.cend(), [](const auto& item) {
        return item.kind == MenuItemDescription::Kind::Submenu && find(item.children, "component.transfer");
    }));
    QVERIFY(!find(menu(CommandMenuSurface::Tab), "component.transfer"));
    QVERIFY(find(menu(CommandMenuSurface::Group), "component.transfer"));
    auto* view = s.show(); QVERIFY(view);
    const auto paneId = manager.model().tab(tab)->activePane;
    QTRY_VERIFY(s.workspace->content(paneId));
    auto* content = s.workspace->content(paneId);
    const auto point = content->mapToScene(content->boundingRect().center()).toPoint();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
    QCoreApplication::sendEvent(view, &event);
    QTRY_VERIFY(popup(view));
    QPointer<quick::PopupMenu> open = s.menu(); QVERIFY(open);
    open->activate(*find(pane, "component.transfer"));
    QTRY_COMPARE(calls, 1);
    open->dismiss();
    QTRY_VERIFY(!open);
    QCOMPARE(calls, 1);
    const auto other = manager.addTab(s.window, {"Notes", "test.notes", {}});
    QVERIFY(!find(menu(CommandMenuSurface::Pane), "component.transfer"));
    QVERIFY(manager.model().tab(tab) && manager.model().tab(other));
}
// A row chosen in a group's menu runs once, after the menu has gone.
void ExtensionApiTest::contextActionsExecuteOnceAfterTheirMenuIsDeleted() {
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {"A", "test", {}});
    int calls = 0;
    Command command{"component.once", "Once", "Tools", {}, {}, [&](const CommandContext &) {
                        ++calls;
                        return true;
                    }};
    command.contextMenus = {{ContextMenuTarget::Group, {}, {}, 0}};
    QVERIFY(manager.commands().add(command));
    auto* view = s.show(); QVERIFY(view);
    auto context = manager.context(s.window);
    context.group = manager.model().groupForTab(tab);
    s.dock()->showContextMenu(CommandMenuSurface::Group, context, view->mapToGlobal(QPoint(60, 60)));
    QTRY_VERIFY(popup(view));
    QPointer<quick::PopupMenu> open = s.menu(); QVERIFY(open);
    auto* shown = popup(view); QVERIFY(QTest::qWaitForWindowExposed(shown));
    click(shown, "component.once");
    QTRY_COMPARE(calls, 1);
    QTRY_VERIFY(!open);
    QCoreApplication::processEvents();
    QCOMPARE(calls, 1);
}
// A tab menu still open after its tab closed runs nothing on another tab.
void ExtensionApiTest::closedContextTargetsCannotAffectAnotherTab() {
    Shown s;
    auto& manager = s.manager;
    const auto first = manager.addTab(s.window, {"A", "test", {}});
    auto* view = s.show(); QVERIFY(view);
    auto* bar = s.dock()->group(manager.model().groupForTab(first))->tabBar();
    const auto point = bar->controller().tabRect(0).center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, bar->mapToGlobal(point).toPoint());
    QCoreApplication::sendEvent(bar, &event);
    QTRY_VERIFY(popup(view));
    QPointer<quick::PopupMenu> open = s.menu(); QVERIFY(open);
    auto captured = manager.context(s.window);
    captured.tab = first;
    const auto close = find(describeContextMenu(CommandMenuSurface::Tab, &manager, captured), "workspace.closeTab");
    QVERIFY(close);
    const auto second = manager.addTab(s.window, {"B", "test", {}});
    QVERIFY(manager.closeTab(first));
    QVERIFY(open);
    open->activate(*close);
    QTest::qWait(50);
    QCoreApplication::processEvents();
    QVERIFY(manager.model().tab(second));
}
void ExtensionApiTest::bindingBatchesExposeOnlyTheCommittedState() {
    CommandRegistry registry;
    QVERIFY(registry.add(
        {"one", "One", "Test", QKeySequence("Ctrl+1"), {}, [](const CommandContext &) { return true; }}));
    QVERIFY(registry.add(
        {"two", "Two", "Test", QKeySequence("Ctrl+2"), {}, [](const CommandContext &) { return true; }}));
    int notifications = 0;
    bool complete = false;
    registry.setBindingsChangedHandler([&] {
        ++notifications;
        complete = registry.bindings("one")[0].sequence == QKeySequence("Ctrl+3") &&
                   registry.bindings("two")[0].sequence == QKeySequence("Ctrl+4");
    });
    QVERIFY(!registry.setBindingsBatch(
        {{"one", {{QKeySequence("Ctrl+3"), {}}}}, {"two", {{QKeySequence("Ctrl"), {}}}}}));
    QCOMPARE(notifications, 0);
    QCOMPARE(registry.bindings("one")[0].sequence, QKeySequence("Ctrl+1"));
    QVERIFY(registry.setBindingsBatch(
        {{"one", {{QKeySequence("Ctrl+3"), {}}}}, {"two", {{QKeySequence("Ctrl+4"), {}}}}}));
    QCOMPARE(notifications, 1);
    QVERIFY(complete);
}
// A window menu contribution, from the title's menu, runs once even as it
// changes the window's bars.
void ExtensionApiTest::toolbarWindowMenuActionsExecuteOnlyOnce() {
    Shown s;
    auto& manager = s.manager;
    manager.addTab(s.window, {"A", "test", {}});
    int calls = 0;
    Command toggle{"component.windowToggle", "Toggle", "Tools", {}, {}, [&](const CommandContext &) {
                       ++calls;
                       return manager.setStatusBarVisible(s.window, !manager.statusBarVisible(s.window));
                   }};
    toggle.contextMenus = {{ContextMenuTarget::Window, {}, {}, 0}};
    QVERIFY(manager.commands().add(toggle));
    auto* view = s.show(); QVERIFY(view);
    quick::WindowDragAreaItem* title = nullptr;
    for (auto* item : view->contentItem()->findChildren<QQuickItem*>())
        if (auto* area = dynamic_cast<quick::WindowDragAreaItem*>(item); area && area->isVisible() && area->menuRequested) title = area;
    QVERIFY(title);
    const auto point = title->boundingRect().center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point.toPoint(), title->mapToGlobal(point).toPoint());
    QCoreApplication::sendEvent(title, &event);
    QTRY_VERIFY(popup(view));
    auto* shown = popup(view); QVERIFY(QTest::qWaitForWindowExposed(shown));
    const bool before = manager.statusBarVisible(s.window);
    click(shown, "component.windowToggle");
    QTRY_COMPARE(manager.statusBarVisible(s.window), !before);
    QTest::qWait(50);
    QCoreApplication::processEvents();
    QCOMPARE(manager.statusBarVisible(s.window), !before);
    QCOMPARE(calls, 1);
}
// A command state query, as the workspace refreshes its menus, may delete
// the manager; the workspace and its window go with it.
void ExtensionApiTest::commandStateCallbacksMayDestroyTheWindowHost() {
    auto s = std::make_unique<Shown>();
    s->manager.addTab(s->window, {"A", "test", {}});
    QVERIFY(s->show());
    QPointer<QQuickWindow> view = s->workspace->window(s->window);
    bool destroy = false;
    QVERIFY(s->manager.commands().add({"component.destroy", "Destroy", "Test", {},
                                       [&](const CommandContext &) {
                                           if (destroy) s.reset();
                                           return true;
                                       },
                                       [](const CommandContext &) { return true; },
                                       {"Component"}}));
    QCoreApplication::processEvents();
    destroy = true;
    emit s->manager.commandsChanged();
    QTRY_VERIFY(!s);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(view.isNull());
}
// Registering commands queries no state at once; changes in one turn of
// the event loop refresh the menus once, without a command already removed.
void ExtensionApiTest::catalogRegistrationDefersEnabledCallbacksAndCoalescesRefresh() {
    Shown s;
    auto& manager = s.manager;
    manager.addTab(s.window, {"A", "test", {}});
    auto* view = s.show(); QVERIFY(view);
    QCoreApplication::processEvents();
    int checks = 0, notifications = 0;
    QObject::connect(&manager, &WindowManager::commandsChanged, &manager, [&] { ++notifications; });
    QVERIFY(manager.commands().add({"component.deferred", "Deferred", "Tools", {},
                                    [&](const CommandContext &) {
                                        ++checks;
                                        return true;
                                    },
                                    [](const CommandContext &) { return true; },
                                    {"Component"}}));
    QVERIFY(manager.commands().add({"component.transient", "Transient", "Tools", {}, {},
                                    [](const CommandContext &) { return true; },
                                    {"Temporary"}}));
    QVERIFY(manager.commands().remove("component.transient"));
    QCOMPARE(checks, 0);
    QCOMPARE(notifications, 0);
    QTRY_COMPARE(notifications, 1);
    QTRY_VERIFY(checks > 0);
    const auto bar = describeApplicationMenu(CommandMenuSurface::Application, &manager, s.window);
    QVERIFY(find(bar, "component.deferred"));
    QVERIFY(!find(bar, "component.transient"));
}
QTEST_MAIN(ExtensionApiTest)
#include "extension_api_test.moc"
