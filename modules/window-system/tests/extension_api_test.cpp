// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "chrome/toolbar_description.hpp"
#include "commands/menu_description.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/window_drag_area_item.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_tabs.hpp"
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>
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
    WindowManager manager;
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
QQuickItem* newTabButtonOf(const quick::GroupItem* group)
{
    if (!group || !group->window()) return nullptr;
    quick::arrangeItems(group->window()->contentItem());
    auto* button = group->findChild<QQuickItem*>(QStringLiteral("NewTabButton"));
    return button && button->isVisible() && button->width() > 0 ? button : nullptr;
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
    void aToolbarCommandMayTakeItselfAway();
    void toolbarWindowMenuActionsExecuteOnlyOnce();
    void commandStateCallbacksMayDestroyTheWindowHost();
    void catalogRegistrationDefersEnabledCallbacksAndCoalescesRefresh();
    void theNewTabButtonCreatesInItsOwnGroup();
    void aCreationQueryMayDestroyTheWindowHost();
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
    // What the content can do comes first, what is for all of it last.
    QCOMPARE(pane.first().action.title, QStringLiteral("Transfer"));
    QVERIFY(manager.commands().add({.id = "component.anywhere", .title = "Anywhere", .execute = [](const CommandContext&) { return true; },
                                    .contextMenus = {{ContextMenuTarget::Pane, {}, {}, 0}}}));
    QCOMPARE(menu(CommandMenuSurface::Pane).first().action.title, QStringLiteral("Transfer"));
    QCOMPARE(menu(CommandMenuSurface::Pane).last().commandId, QStringLiteral("component.anywhere"));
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
    quick::GroupItem* group = nullptr;
    QTRY_VERIFY((group = s.dock()->group(manager.model().groupForTab(first))) && test::tabReady(group, first));
    QTest::mouseClick(view, Qt::RightButton, {}, view->mapFromGlobal(test::tabPoint(group, first)));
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
// Asked whether it can run, a command of a toolbar may find that it is over.
void ExtensionApiTest::aToolbarCommandMayTakeItselfAway() {
    Shown s;
    auto& manager = s.manager;
    manager.addTab(s.window, {"A", "test", {}});
    bool over = false;
    QVERIFY(manager.commands().add({.id = "component.passing", .title = "Passing",
                                    .enabled = [&](const CommandContext&) { return !over || !manager.commands().remove("component.passing"); },
                                    .execute = [](const CommandContext&) { return true; }}));
    QVERIFY(manager.registerToolbar({"component.bar", "Component", {"component.passing", "window.settings"}}));
    QVERIFY(s.show());
    over = true;
    QVERIFY(manager.setStatusBarVisible(s.window, !manager.statusBarVisible(s.window)));
    QTRY_VERIFY(!manager.commands().find("component.passing"));
    const auto bars = describeCommandToolbars(&manager, s.window);
    const auto bar = std::ranges::find_if(bars, [](const auto& each) { return each.toolbar.id == "component.bar"; });
    QVERIFY(bar != bars.end());
    QCOMPARE(bar->actions.size(), 1);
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
// The new tab button of an unfocused group asks the host for a tab there.
void ExtensionApiTest::theNewTabButtonCreatesInItsOwnGroup() {
    Shown s;
    auto& manager = s.manager;
    const auto left = manager.addTab(s.window, {"Left", "test", {}}), right = manager.addTab(s.window, {"Right", "test", {}});
    const auto group = manager.model().groupForTab(left);
    QVERIFY(manager.moveTab(right, group, Placement::Right));
    QVector<CommandContext> received;
    QVERIFY(manager.commands().add({"test.new", "New", "Test", {}, {}, [&](const CommandContext& context) {
        received.append(context);
        return !manager.addTab(context.window, {"Created", "test", {}}, context.group).isNull();
    }}));
    QVERIFY(manager.setTabCreationCommands("test.new", {"test.new"}));
    QVERIFY(manager.activateTab(right));
    auto* view = s.show(); QVERIFY(view);
    QQuickItem* button = nullptr;
    QTRY_VERIFY((button = newTabButtonOf(s.dock()->group(group))));
    QTest::mouseClick(view, Qt::LeftButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
    QTRY_COMPARE(received.size(), 1);
    QCOMPARE(received.first().group, group); QCOMPARE(received.first().tab, left);
    QCOMPARE(manager.model().group(group)->tabs.size(), 2);
    QCOMPARE(manager.model().group(manager.model().groupForTab(right))->tabs.size(), 1);
}
// Opening the menu of tab types asks each command for its state, which may
// delete the manager with the button's window.
void ExtensionApiTest::aCreationQueryMayDestroyTheWindowHost() {
    auto s = std::make_unique<Shown>();
    const auto tab = s->manager.addTab(s->window, {"A", "test", {}});
    // Armed only for the menu: the workspace also asks as it syncs.
    bool armed = false;
    QVERIFY(s->manager.commands().add({"test.destroy", "Destroy", "Test", {},
        [&](const CommandContext&) { if (armed) s.reset(); return true; }, [](const CommandContext&) { return true; }}));
    QVERIFY(s->manager.setTabCreationCommands("test.destroy", {"test.destroy"}));
    auto* view = s->show(); QVERIFY(view);
    QPointer<QQuickWindow> window = view;
    QPointer<quick::GroupItem> group = s->dock()->group(s->manager.model().groupForTab(tab)); QVERIFY(group);
    QQuickItem* button = nullptr;
    QTRY_VERIFY((button = newTabButtonOf(group)));
    const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
    armed = true;
    QTest::mouseClick(view, Qt::RightButton, {}, point);
    QVERIFY(!s);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!window && !group);
}
WINDOW_SYSTEM_TEST_MAIN(ExtensionApiTest, "extension-api", Gui)
#include "extension_api_test.moc"
