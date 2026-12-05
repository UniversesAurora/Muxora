// SPDX-License-Identifier: MIT
// Phase 10.4b: popup input and lifetime. Dimensions: disabled/hidden/separator
// rows, keyboard cascades, outside capture, screen edge, owner destruction.
#include "quick/popup_menu.hpp"
#include <window_system/localization.hpp>
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/tab_icon_item.hpp"
#include "quick/tab_label_text_item.hpp"
#include "quick/window_chrome_item.hpp"
#include "native_input.hpp"
#include "platform/popup_frame.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/interface_appearance.hpp>
#include <QAccessible>
#include <QContextMenuEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <functional>
#include <memory>

using namespace window_system;
using window_system::quick::PopupMenu;
using namespace quick_menu_test;

namespace {
MenuItemDescription action(QString id, bool enabled = true)
{
    MenuItemDescription result;
    result.id = result.commandId = id;
    result.action.title = std::move(id);
    result.action.enabled = enabled;
    return result;
}
class InputItem final : public QQuickItem {
public:
    explicit InputItem(QQuickItem* parent) : QQuickItem(parent) { setAcceptedMouseButtons(Qt::LeftButton); }
    int presses = 0;
protected:
    void mousePressEvent(QMouseEvent* event) override { ++presses; event->accept(); }
};
// Opens the tab list of `tab`'s group.
QQuickWindow* openTabList(const WindowManager& manager, QuickWorkspace& workspace, WindowId window, TabId tab)
{
    auto* view = workspace.window(window);
    auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
    auto* button = dock->group(manager.model().groupForTab(tab))->findChild<quick::ButtonItem*>("TabListButton");
    if (!button) return nullptr;
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    if (!QTest::qWaitFor([&] { return popup(view); }) || !QTest::qWaitForWindowExposed(popup(view))) return nullptr;
    return popup(view);
}
// The first child item of `parent` that is a `T`.
template<typename T> T* childOfType(const QQuickItem* parent)
{
    for (auto* child : parent->childItems()) if (auto* found = dynamic_cast<T*>(child)) return found;
    return nullptr;
}
// Hovers `tab`'s row and clicks its `action`.
bool clickRowAction(QQuickWindow* menu, TabId tab, const QString& action)
{
    auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces));
    if (!row) return false;
    native_input::mouse(menu, row->mapToScene(row->boundingRect().center()).toPoint());
    auto* button = namedItem(row, action);
    if (!button || !QTest::qWaitFor([&] { return button->isVisible(); })) return false;
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    return true;
}
}

class QuickPopupMenuTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*"));
    }

    void keyboardSkipsUnavailableRowsAndPreservesPayload_data()
    {
        QTest::addColumn<int>("key");
        QTest::newRow("down") << int(Qt::Key_Down);
        QTest::newRow("home") << int(Qt::Key_Home);
        QTest::newRow("end") << int(Qt::Key_End);
    }
    void keyboardSkipsUnavailableRowsAndPreservesPayload()
    {
        QFETCH(int, key);
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto disabled = action("disabled", false), hidden = action("hidden"), chosen = action("chosen");
        hidden.action.visible = false;
        chosen.action.checkable = true; chosen.action.checked = true;
        chosen.action.shortcut = "Ctrl+Shift+K"; chosen.arguments.insert("value", 42);
        MenuItemDescription separator; separator.kind = MenuItemDescription::Kind::Separator;
        PopupMenu menu(defaultTheme());
        QString command; QVariantMap arguments;
        connect(&menu, &PopupMenu::triggered, this, [&](const auto& item) { command = item.commandId; arguments = item.arguments; });
        QSignalSpy closed(&menu, &PopupMenu::closed);
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {disabled, hidden, separator, chosen}));
        QTRY_VERIFY(popup(&window));
        auto* view = popup(&window);
        QTest::keyClick(view, Qt::Key(key));
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(command, QString("chosen"));
        QCOMPARE(arguments.value("value").toInt(), 42);
        QTRY_COMPARE(closed.count(), 1);
        QVERIFY(!popup(&window));
    }

    void nestedKeyboardAndEscapeRestoreFocus_data()
    {
        QTest::addColumn<bool>("execute");
        QTest::newRow("escape") << false;
        QTest::newRow("execute") << true;
    }
    void nestedKeyboardAndEscapeRestoreFocus()
    {
        QFETCH(bool, execute);
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QQuickItem input(window.contentItem()); input.setSize({100, 30}); input.forceActiveFocus();
        auto branch = action("branch"); branch.kind = MenuItemDescription::Kind::Submenu;
        branch.children = {action("nested")};
        PopupMenu menu(defaultTheme());
        QSignalSpy triggered(&menu, &PopupMenu::triggered), closed(&menu, &PopupMenu::closed);
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {branch, action("last")}));
        QTRY_VERIFY(popup(&window));
        auto* root = popup(&window);
        QTest::keyClick(root, Qt::Key_Down); QTest::keyClick(root, Qt::Key_Right);
        QTRY_VERIFY(popup(root));
        if (execute) QTest::keyClick(popup(root), Qt::Key_Return);
        else {
            QTest::keyClick(popup(root), Qt::Key_Escape);
            QTRY_VERIFY(!popup(root));
            QVERIFY(root->isVisible());
            QTest::keyClick(root, Qt::Key_Escape);
        }
        QTRY_COMPARE(closed.count(), 1);
        QCOMPARE(triggered.count(), execute ? 1 : 0);
        if (execute) QCOMPARE(triggered.first().first().value<MenuItemDescription>().commandId, QString("nested"));
        QTRY_VERIFY(input.hasActiveFocus());
    }

    void unopenedBranchesDeferRowsAndUseTheLatestCatalog()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto deep = action("deep"); deep.kind = MenuItemDescription::Kind::Submenu;
        deep.children = {action("old-leaf")};
        auto branch = action("branch"); branch.kind = MenuItemDescription::Kind::Submenu;
        branch.children = {deep};
        auto root = action("root"); root.kind = MenuItemDescription::Kind::Submenu;
        root.children = {branch, action("last")};
        QVector<MenuItemDescription> items{root};
        auto menu = std::make_unique<PopupMenu>(defaultTheme());
        menu->setRefreshHandler([&] { return items; });
        auto* bar = menu->createMenuBar(window.contentItem(), items);
        bar->setSize({600, bar->implicitHeight()});
        const auto entry = [&](const QString& id) -> quick::MenuEntry* {
            for (auto* candidate : menu->findChildren<quick::MenuEntry*>())
                if (candidate->id() == id) return candidate;
            return nullptr;
        };
        QVERIFY(entry("branch"));
        QVERIFY(!entry("deep"));
        QVERIFY(!entry("old-leaf"));
        items[0].action.title = "Updated root";
        auto next = action("new-leaf"); next.arguments.insert("value", 42);
        items[0].children[0].children[0].children = {next};
        menu->requestCatalogRefresh();
        QTRY_COMPARE(entry("root")->title(), QString("Updated root"));
        QVERIFY(!entry("deep"));
        QVERIFY(!entry("new-leaf"));
        QSignalSpy triggered(menu.get(), &PopupMenu::triggered);
        auto* button = namedItem(bar, QStringLiteral("root")); QVERIFY(button);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(popup(&window));
        auto* first = popup(&window);
        QVERIFY(entry("deep"));
        QVERIFY(!entry("new-leaf"));
        QTest::keyClick(first, Qt::Key_Down);
        QTest::keyClick(first, Qt::Key_Right);
        QTRY_VERIFY(popup(first));
        auto* second = popup(first);
        QPointer<quick::MenuEntry> leaf = entry("new-leaf"); QVERIFY(leaf);
        QVERIFY(!entry("old-leaf"));
        QTest::keyClick(second, Qt::Key_Right);
        QTRY_VERIFY(popup(second));
        QTest::keyClick(popup(second), Qt::Key_Return);
        QTRY_COMPARE(triggered.count(), 1);
        const auto invoked = triggered.first().first().value<MenuItemDescription>();
        QCOMPARE(invoked.commandId, QString("new-leaf"));
        QCOMPARE(invoked.arguments.value("value").toInt(), 42);
        menu.reset();
        QVERIFY(!leaf);
        QTRY_VERIFY(!popup(&window));
    }

    void outsideClickOnlyDismissesAndReleasesCapture()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        InputItem input(window.contentItem()); input.setPosition({20, 300}); input.setSize({150, 60});
        PopupMenu menu(defaultTheme()); QSignalSpy closed(&menu, &PopupMenu::closed);
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {action("item")}));
        QTRY_VERIFY(popup(&window));
        native_input::mouse(&window, {80, 330}, true);
        QTRY_COMPARE(closed.count(), 1);
        QCOMPARE(input.presses, 0);
        native_input::mouse(&window, {80, 330}, true);
        QTRY_COMPARE(input.presses, 1);
    }

    // Closing the owner with its menu open releases the popup windows and
    // leaves later menus their mouse grab. Owners hide before they are
    // deleted, as workspace windows do.
    void ownerClosingReleasesPopupWindows()
    {
        auto window = std::make_unique<QQuickWindow>();
        window->resize(600, 400); window->show(); window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window.get()));
        auto* menu = new PopupMenu(defaultTheme(), window.get());
        QVERIFY(menu->open(window->contentItem(), window->mapToGlobal(QPoint(30, 40)), {action("item")}));
        QTRY_VERIFY(popup(window.get()));
        const QPointer<QQuickWindow> view(popup(window.get()));
        const QPointer<PopupMenu> session(menu);
        window->hide();
        window.reset();
        QVERIFY(!session);
        QTRY_VERIFY(!view);
        // Later menus still take the mouse: an outside click closes them.
        QQuickWindow next;
        next.resize(600, 400); next.show(); next.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&next));
        PopupMenu later(defaultTheme()); QSignalSpy closed(&later, &PopupMenu::closed);
        QVERIFY(later.open(next.contentItem(), next.mapToGlobal(QPoint(30, 40)), {action("item")}));
        QTRY_VERIFY(popup(&next));
        native_input::mouse(&next, {400, 330}, true);
        QTRY_COMPARE(closed.count(), 1);
    }

    void positionPrefersLeftBelowAndFallsBackRightAbove_data()
    {
        QTest::addColumn<QRect>("anchor"); QTest::addColumn<QSize>("size");
        QTest::addColumn<QRect>("available"); QTest::addColumn<QPoint>("expected");
        const QRect screen(0, 0, 1000, 800);
        QTest::newRow("left-below") << QRect(120, 90, 80, 24) << QSize(240, 170) << screen << QPoint(120, 114);
        QTest::newRow("right-below") << QRect(950, 90, 40, 24) << QSize(240, 170) << screen << QPoint(750, 114);
        QTest::newRow("left-above") << QRect(120, 740, 80, 24) << QSize(240, 170) << screen << QPoint(120, 570);
        QTest::newRow("right-above") << QRect(950, 740, 40, 24) << QSize(240, 170) << screen << QPoint(750, 570);
        QTest::newRow("negative-monitor") << QRect(-1900, -720, 80, 24) << QSize(240, 170)
            << QRect(-1920, -800, 1920, 800) << QPoint(-1900, -696);
        QTest::newRow("oversize-clamp") << QRect(120, 90, 80, 24) << QSize(1240, 1170) << screen << QPoint(0, 0);
        QTest::newRow("trigger-outside-workarea") << QRect(-10, -10, 5, 5) << QSize(240, 170) << screen << QPoint(0, 0);
    }
    void positionPrefersLeftBelowAndFallsBackRightAbove()
    {
        QFETCH(QRect, anchor); QFETCH(QSize, size); QFETCH(QRect, available); QFETCH(QPoint, expected);
        QCOMPARE(popupMenuPosition(anchor, size, available), expected);
    }

    // A menu dropped from a trigger keeps to it on the trigger's screen: in
    // the work area's corner its right edge meets the trigger's above it,
    // elsewhere its left edge does below it.
    void droppedMenusKeepToTheirTrigger()
    {
        QQuickWindow window;
        window.resize(320, 200); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto area = window.screen()->availableGeometry();
        const QRect corner(area.right() - 32, area.bottom() - 30, 30, 24);
        const QRect open(area.left() + 20, area.top() + 20, 30, 24);
        for (const auto& trigger : {corner, open}) {
            PopupMenu menu(defaultTheme());
            QVERIFY(menu.open(window.contentItem(), trigger, {action("First command"), action("Second command")}));
            QTRY_VERIFY(popup(&window));
            auto* shown = popup(&window);
            QVERIFY(QTest::qWaitForWindowExposed(shown));
            const auto expected = trigger == corner
                ? QPoint(trigger.right() + 1 - shown->width(), trigger.top() - shown->height())
                : trigger.bottomLeft() + QPoint(0, 1);
            QTRY_COMPARE(shown->position(), expected);
            QVERIFY(area.contains(shown->geometry()));
            menu.dismiss();
            QTRY_VERIFY(!popup(&window));
        }
    }

    void screenEdgeAndScrollingKeepTheLastCommandReachable()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVector<MenuItemDescription> items;
        for (int index = 0; index < 100; ++index) items.append(action(QString::number(index)));
        PopupMenu menu(defaultTheme());
        QString command;
        connect(&menu, &PopupMenu::triggered, this, [&](const auto& item) { command = item.commandId; });
        const auto available = window.screen()->availableGeometry();
        QVERIFY(menu.open(window.contentItem(), available.bottomRight() - QPoint(1, 1), items));
        QTRY_VERIFY(popup(&window));
        auto* view = popup(&window);
        QTRY_VERIFY(available.contains(view->geometry()));
        QTest::keyClick(view, Qt::Key_End); QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(command, QString("99"));
    }

    void workspaceMenusKeepSelectionAndCloseTheCapturedTab_data()
    {
        QTest::addColumn<int>("source");
        QTest::newRow("tab-strip") << 0;
        QTest::newRow("sidebar") << 1;
        QTest::newRow("peek-header") << 2;
        QTest::newRow("pinned-strip") << 3;
    }
    // A menu on an inactive tab acts on that tab without activating it; the
    // close guard gets that tab alone.
    void workspaceMenusKeepSelectionAndCloseTheCapturedTab()
    {
        QFETCH(int, source);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto target = manager.addTab(window, {QStringLiteral("Target")});
        if (source == 3) {
            QVERIFY(manager.moveTabToEdge(first, Edge::Left, true));
            QVERIFY(manager.moveTab(target, manager.model().groupForTab(first)));
        } else if (source) QVERIFY(manager.moveTabToEdgeBar(target, window, Edge::Left));
        QVERIFY(manager.activateTab(first));
        QVector<TabId> closed;
        manager.setCloseGuard([&](const QVector<TabId>& ids) { closed = ids; return true; });
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        if (source == 2) {
            dock->showPeek(manager.model().groupForTab(target), target);
            QTRY_VERIFY(dock->peek());
            auto* panel = dock->peek();
            const QPoint point(30, 5);
            QContextMenuEvent event(QContextMenuEvent::Mouse, panel->mapToScene(point).toPoint(), panel->mapToGlobal(point).toPoint());
            QCoreApplication::sendEvent(view, &event);
            QTRY_VERIFY(popup(view));
            QTest::keyClick(popup(view), Qt::Key_Escape);
            QTRY_VERIFY(!popup(view));
            QVERIFY(dock->peek());
            QCoreApplication::sendEvent(view, &event);
        } else if (source == 1) {
            QTRY_VERIFY(dock->rail(Edge::Left));
            auto* button = dock->rail(Edge::Left)->buttons().first();
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier,
                button->mapToScene(button->boundingRect().center()).toPoint());
        } else {
            auto* group = dock->group(manager.model().groupForTab(target)); QVERIFY(group);
            auto* bar = group->tabBar();
            const auto point = bar->controller().tabRect(bar->controller().indexOf(target)).center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, bar->mapToScene(point).toPoint(), bar->mapToGlobal(point).toPoint());
            QCoreApplication::sendEvent(view, &event);
        }
        QTRY_VERIFY(popup(view));
        QCOMPARE(manager.context().tab, source == 2 ? target : first);
        if (source != 2) QCOMPARE(manager.model().group(manager.model().groupForTab(first))->activeTab, first);
        auto* menu = popup(view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* close = namedItem(menu->contentItem(), QStringLiteral("workspace.closeTab")); QVERIFY(close);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
            close->mapToScene(close->boundingRect().center()).toPoint());
        QTRY_VERIFY(!manager.model().tab(target));
        QCOMPARE(closed, QVector<TabId>{target});
        QCOMPARE(manager.context().tab, first);
        QVERIFY(manager.model().tab(first));
        QCOMPARE(manager.model().group(manager.model().groupForTab(first))->activeTab, first);
        QTRY_VERIFY(!popup(view));
        manager.setCloseGuard({});
    }

    void paneMenuTargetsThePaneUnderThePointer()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Panes")});
        const auto first = manager.model().tab(tab)->activePane;
        const auto target = manager.splitPane(tab, first, Placement::Right); QVERIFY(!target.isNull());
        QVERIFY(manager.focusPane(tab, first));
        QTRY_VERIFY(workspace.content(target) && workspace.content(target)->window());
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* content = workspace.content(target);
        const auto point = content->mapToScene(content->boundingRect().center()).toPoint();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
        QCoreApplication::sendEvent(view, &event);
        QTRY_VERIFY(popup(view));
        QCOMPARE(manager.context().pane, target);
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* close = namedItem(menu->contentItem(), QStringLiteral("pane.close")); QVERIFY(close);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, close->mapToScene(close->boundingRect().center()).toPoint());
        QTRY_VERIFY(!manager.model().panes(tab).contains(target));
        QCOMPARE(manager.model().panes(tab), QVector<PaneId>{first});
    }

    void managerMenuRequestsUseTheQuickWindow()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto second = manager.addTab(window, {QStringLiteral("Second")});
        const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Folder")); QVERIFY(!folder.isNull());
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        const auto global = view->mapToGlobal(QPoint(80, 80));
        manager.showTabFolderMenu(folder, global);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* ungroup = namedItem(menu->contentItem(), QStringLiteral("tabFolder.ungroup")); QVERIFY(ungroup);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, ungroup->mapToScene(ungroup->boundingRect().center()).toPoint());
        QTRY_VERIFY(!manager.model().folder(folder));
        QVERIFY(manager.model().tab(first)); QVERIFY(manager.model().tab(second));
        manager.showGroupMenu(manager.model().groupForTab(first), global);
        QTRY_VERIFY(popup(view));
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
    }

    void tabListActionsFollowTheTabAcrossReordering_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::newRow("activate") << QString{};
        QTest::newRow("close") << QStringLiteral("close");
        QTest::newRow("unstick") << QStringLiteral("unstick");
    }
    void tabListActionsFollowTheTabAcrossReordering()
    {
        QFETCH(QString, operation);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto target = manager.addTab(window, {QStringLiteral("Target & title")});
        if (operation == "unstick") QVERIFY(manager.setTabSticky(target, true));
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window); QVERIFY(view);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* group = dock->group(manager.model().groupForTab(target)); QVERIFY(group);
        auto* button = group->findChild<quick::ButtonItem*>("TabListButton"); QVERIFY(button);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
            button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* row = namedItem(menu->contentItem(), target.toString(QUuid::WithoutBraces)); QVERIFY(row);
        if (operation != "unstick") QVERIFY(manager.reorderTab(target, false));
        if (!operation.isEmpty()) {
            native_input::mouse(menu, row->mapToScene(row->boundingRect().center()).toPoint());
            row = namedItem(row, operation); QVERIFY(row);
            QTRY_VERIFY(row->isVisible());
        }
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
            row->mapToScene(row->boundingRect().center()).toPoint());
        QTRY_VERIFY(!popup(view));
        if (operation == "close") QTRY_VERIFY(!manager.model().tab(target));
        else if (operation == "unstick") QTRY_VERIFY(!manager.isTabSticky(target));
        else QTRY_COMPARE(manager.context().tab, target);
        QVERIFY(manager.model().tab(first));
    }

    // The list of an overflowing strip holds every tab in the strip's order,
    // the scrolled-away ones too, each title after its icon; a row shows its
    // close action only under the pointer, and closing from it closes that
    // tab and the list.
    void tabListHoldsEveryTabAndShowsCloseOnHover()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("List"), QSize(420, 300)});
        QVector<TabId> tabs;
        for (int index = 0; index < 18; ++index) tabs << manager.addTab(window, {QStringLiteral("Session %1").arg(index)});
        QVERIFY(manager.activateTab(tabs.last()));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        QTRY_VERIFY(dock->group(manager.model().groupForTab(tabs[0]))->tabBar()->controller().scrollOffset() > 0);
        auto* menu = openTabList(manager, workspace, window, tabs[0]); QVERIFY(menu);
        qreal previous = -1;
        for (const auto tab : tabs) {
            auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces)); QVERIFY(row);
            const auto top = row->mapToScene(QPointF()).y();
            QVERIFY(top > previous); previous = top;
            // The rows are laid out before the menu shows.
            auto* label = row->property("contentItem").value<QQuickItem*>(); QVERIFY(label);
            auto* icon = childOfType<quick::TabIconItem>(label); QVERIFY(icon && icon->isVisible());
            auto* title = childOfType<quick::TabLabelTextItem>(label); QVERIFY(title);
            QVERIFY2(title->mapToScene(QPointF()).x() >= icon->mapToScene(QPointF(icon->width(), 0)).x(),
                qPrintable(manager.model().tab(tab)->title));
        }
        auto* row = namedItem(menu->contentItem(), tabs[2].toString(QUuid::WithoutBraces));
        auto* close = namedItem(row, QStringLiteral("close"));
        QVERIFY(!close || !close->isVisible());
        // Hovering a row shows its close action; moving to the next row
        // hides it again. Neither changes the selection.
        auto* next = namedItem(menu->contentItem(), tabs[3].toString(QUuid::WithoutBraces)); QVERIFY(next);
        native_input::mouse(menu, row->mapToScene(QPointF(3, row->height() / 2)).toPoint());
        QTRY_VERIFY((close = namedItem(row, QStringLiteral("close"))) && close->isVisible());
        native_input::mouse(menu, next->mapToScene(QPointF(3, next->height() / 2)).toPoint());
        QTRY_VERIFY(!close->isVisible());
        QCOMPARE(manager.context().tab, tabs.last());
        QVERIFY(clickRowAction(menu, tabs[2], QStringLiteral("close")));
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!manager.model().tab(tabs[2]));
        QCOMPARE(manager.model().group(manager.model().groupForTab(tabs[0]))->tabs.size(), tabs.size() - 1);
    }

    // Only sticky rows offer to unstick, named as the action. Unsticking a
    // tab from the list keeps the selection, the tab's content and the other
    // sticky tab, and moves the tab to the start of the regular run. A
    // sticky row's close action closes its own tab.
    void tabListUnsticksWithoutActivatingOrClosing_data()
    {
        QTest::addColumn<bool>("active"); QTest::newRow("active") << true; QTest::newRow("inactive") << false;
    }
    void tabListUnsticksWithoutActivatingOrClosing()
    {
        QFETCH(bool, active);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto moving = manager.addTab(window, {QStringLiteral("First")});
        const auto other = manager.addTab(window, {QStringLiteral("Second")});
        const auto plain = manager.addTab(window, {QStringLiteral("Third")});
        QVERIFY(manager.setTabSticky(moving, true)); QVERIFY(manager.setTabSticky(other, true));
        const auto group = manager.model().groupForTab(moving);
        QVERIFY(manager.activateTab(moving));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        // The tab's content exists once it has shown.
        const auto pane = manager.model().tab(moving)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        const QPointer<QQuickItem> content = workspace.content(pane);
        const auto selected = active ? moving : plain; QVERIFY(manager.activateTab(selected));

        auto* menu = openTabList(manager, workspace, window, moving); QVERIFY(menu);
        const auto unstick = QCoreApplication::translate("WindowSystem", "Unstick tab");
        for (const auto tab : {moving, other, plain}) {
            auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces)); QVERIFY(row);
            auto* button = qobject_cast<quick::ButtonItem*>(namedItem(row, QStringLiteral("unstick")));
            QCOMPARE(bool(button), tab != plain);
            if (!button) continue;
            QVERIFY(button->isVisible()); QCOMPARE(button->toolTip(), unstick);
            QCOMPARE(QAccessible::queryAccessibleInterface(button)->text(QAccessible::Name), unstick);
        }
        QVERIFY(clickRowAction(menu, moving, QStringLiteral("unstick")));
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!manager.isTabSticky(moving)); QVERIFY(manager.isTabSticky(other));
        QCOMPARE(manager.model().group(group)->activeTab, selected);
        QCOMPARE(manager.model().group(group)->tabs, (QVector<TabId>{other, moving, plain}));
        QVERIFY(content); QCOMPARE(workspace.content(pane), content.data());

        // As a hand coming from the list button: a list that opens under a
        // resting pointer shows no row hover until the pointer leaves it.
        native_input::mouse(view, QPoint(view->width() / 2, view->height() / 2));
        menu = openTabList(manager, workspace, window, moving); QVERIFY(menu);
        for (const auto tab : {moving, other, plain}) {
            auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces)); QVERIFY(row);
            QCOMPARE(bool(namedItem(row, QStringLiteral("unstick"))), tab == other);
        }
        QVERIFY(clickRowAction(menu, other, QStringLiteral("close")));
        QTRY_VERIFY(!manager.model().tab(other));
        QVERIFY(manager.model().tab(moving)); QVERIFY(manager.model().tab(plain));
        QVERIFY(manager.model().validate());
    }

    // The list's actions name their tab, not its row: when the popup's
    // closing makes the host remove a tab before it, unsticking still
    // reaches the chosen tab and closes nothing else.
    void tabListUnstickKeepsItsTargetWhenTheListCloses()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        QVector<TabId> tabs;
        for (int index = 0; index < 5; ++index) tabs << manager.addTab(window, {QStringLiteral("Entry %1").arg(index)});
        QVERIFY(manager.setTabSticky(tabs[0], true)); QVERIFY(manager.setTabSticky(tabs[1], true));
        QVERIFY(manager.activateTab(tabs[2]));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* menu = openTabList(manager, workspace, window, tabs[1]); QVERIFY(menu);
        connect(menu, &QWindow::visibleChanged, &manager, [&](bool visible) { if (!visible) manager.closeTab(tabs[0]); });
        QVERIFY(clickRowAction(menu, tabs[1], QStringLiteral("unstick")));
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!manager.isTabSticky(tabs[1]));
        QVERIFY(!manager.model().tab(tabs[0]));
        const auto* group = manager.model().group(manager.model().groupForTab(tabs[1]));
        QCOMPARE(group->tabs, (QVector<TabId>{tabs[1], tabs[2], tabs[3], tabs[4]}));
        QCOMPARE(group->activeTab, tabs[2]);
    }

    // The tab list button opens its list, a press on it while the list is
    // open only closes the list, and the next click opens it again; Esc
    // closes it.
    void tabListButtonTogglesItsList()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("One")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(manager.model().groupForTab(tab))));
        auto* button = group->findChild<quick::ButtonItem*>("TabListButton"); QVERIFY(button);
        const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
        native_input::mouse(view, point, true);
        QTRY_VERIFY(popup(view));
        QVERIFY(!popup(view)->geometry().contains(view->mapToGlobal(point)));
        native_input::mouse(view, point, true);
        QTRY_VERIFY(!popup(view));
        QTest::qWait(200);
        QVERIFY(!popup(view));
        native_input::mouse(view, point, true);
        QTRY_VERIFY(popup(view));
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
    }

    // The tab list checks the active tab's row; hovering another row moves
    // no mark and selects nothing.
    void tabListMarksTheActiveTabWithoutChangingSelection()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        QVector<TabId> tabs;
        for (int index = 0; index < 3; ++index) tabs << manager.addTab(window, {QStringLiteral("Entry %1").arg(index)});
        QVERIFY(manager.setTabColor(tabs[1], QStringLiteral("red")));
        QVERIFY(manager.activateTab(tabs[1]));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* button = dock->group(manager.model().groupForTab(tabs[0]))->findChild<quick::ButtonItem*>("TabListButton");
        QVERIFY(button);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        const auto marks = [&] {
            QVector<bool> checked;
            for (const auto tab : tabs) {
                auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces));
                checked << (row && row->property("checked").toBool());
            }
            return checked;
        };
        QCOMPARE(marks(), (QVector<bool>{false, true, false}));
        auto* first = namedItem(menu->contentItem(), tabs[0].toString(QUuid::WithoutBraces)); QVERIFY(first);
        native_input::mouse(menu, first->mapToScene(first->boundingRect().center()).toPoint());
        QTRY_VERIFY(namedItem(first, QStringLiteral("close")) && namedItem(first, QStringLiteral("close"))->isVisible());
        QCOMPARE(marks(), (QVector<bool>{false, true, false}));
        QCOMPARE(manager.context(window).tab, tabs[1]);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QCOMPARE(manager.context(window).tab, tabs[1]);
    }

    void paneTextMenuPreservesEditingAndReadOnlyActions_data()
    {
        QTest::addColumn<bool>("readOnly");
        QTest::addColumn<QByteArray>("type");
        QTest::newRow("editor") << false << QByteArray("TextEdit");
        QTest::newRow("read-only-editor") << true << QByteArray("TextEdit");
        QTest::newRow("input") << false << QByteArray("TextInput");
        QTest::newRow("read-only-input") << true << QByteArray("TextInput");
    }
    void paneTextMenuPreservesEditingAndReadOnlyActions()
    {
        QFETCH(bool, readOnly);
        QFETCH(QByteArray, type);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; " + type + " { text: 'Alpha Beta'; selectByMouse: true }", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([&](const TabOptions&, PaneId) { return qobject_cast<QQuickItem*>(component.create()); });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Editor")});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane) && workspace.content(pane)->window());
        auto* editor = workspace.content(pane);
        editor->setProperty("readOnly", readOnly);
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        editor->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 0), Q_ARG(int, 5)));
        const auto point = editor->mapToScene(QPointF(20, 5)).toPoint();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
        QCoreApplication::sendEvent(view, &event);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QVERIFY(namedItem(menu->contentItem(), QStringLiteral("pane.close")));
        if (readOnly) {
            auto* remove = namedItem(menu->contentItem(), QStringLiteral("edit.delete")); QVERIFY(remove);
            QVERIFY(!remove->isVisible());
            editor->setProperty("readOnly", false);
            // Both Qt text controls move the cursor and clear the selection
            // when readOnly changes. Restore a selection before deleting.
            QVERIFY(QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 0), Q_ARG(int, 5)));
            QTRY_VERIFY2(remove->isVisible() && remove->isEnabled(), qPrintable(QStringLiteral("visible=%1 enabled=%2 readOnly=%3 selection=%4")
                .arg(remove->isVisible()).arg(remove->isEnabled()).arg(editor->property("readOnly").toBool()).arg(editor->property("selectedText").toString())));
            editor->setProperty("readOnly", true);
            QTRY_VERIFY(!remove->isVisible() && !remove->isEnabled());
        }
        auto* command = namedItem(menu->contentItem(), readOnly ? QStringLiteral("edit.selectAll") : QStringLiteral("edit.delete"));
        QVERIFY(command);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, command->mapToScene(command->boundingRect().center()).toPoint());
        QTRY_VERIFY(!popup(view));
        if (readOnly) QTRY_COMPARE(editor->property("selectedText").toString(), QStringLiteral("Alpha Beta"));
        else {
            QTRY_COMPARE(editor->property("text").toString(), QStringLiteral(" Beta"));
            QContextMenuEvent keyboard(QContextMenuEvent::Keyboard, point, view->mapToGlobal(point));
            QCoreApplication::sendEvent(view, &keyboard);
            QTRY_VERIFY(popup(view));
            menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
            command = namedItem(menu->contentItem(), QStringLiteral("edit.undo")); QVERIFY(command);
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, command->mapToScene(command->boundingRect().center()).toPoint());
            QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("Alpha Beta"));
        }
        QCOMPARE(manager.model().panes(tab), QVector<PaneId>{pane});
    }

    void aCommandQueryCanReleaseTheWorkspace_data()
    {
        QTest::addColumn<bool>("initial");
        QTest::newRow("initial-menu-bar") << true;
        QTest::newRow("context-menu") << false;
    }
    void aCommandQueryCanReleaseTheWorkspace()
    {
        QFETCH(bool, initial);
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Target")});
        Command command;
        command.id = "test.release"; command.title = "Release";
        command.contextMenus = {{ContextMenuTarget::Tab}};
        command.enabled = [&](const CommandContext&) { workspace.reset(); return true; };
        command.execute = [](const CommandContext&) { return true; };
        if (initial) {
            QVERIFY(manager.commands().add(std::move(command)));
            QTRY_VERIFY(!workspace);
            QVERIFY(manager.model().tab(tab));
            return;
        }
        QTRY_VERIFY(workspace->window(window));
        auto* view = workspace->window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* bar = dock->group(manager.model().groupForTab(tab))->tabBar();
        QVERIFY(manager.commands().add(std::move(command)));
        const auto point = bar->controller().tabRect(0).center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, bar->mapToGlobal(point).toPoint());
        QCoreApplication::sendEvent(bar, &event);
        QVERIFY(!workspace);
        QVERIFY(manager.model().tab(tab));
    }

    void floatingTitleMenuTargetsItsOwnWindow()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto main = manager.createWindow();
        const auto first = manager.addTab(main, {QStringLiteral("Main")});
        const auto floating = manager.createWindow(WindowKind::Floating);
        const auto second = manager.addTab(floating, {QStringLiteral("Floating")});
        QTRY_VERIFY(workspace.window(floating));
        auto* view = workspace.window(floating);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* chrome = view->contentItem()->findChild<quick::WindowChromeItem*>(); QVERIFY(chrome);
        const auto point = chrome->mapToScene(chrome->boundingRect().center()).toPoint();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
        QCoreApplication::sendEvent(view, &event);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* kind = namedItem(menu->contentItem(), QStringLiteral("window.kind")); QVERIFY(kind);
        native_input::mouse(menu, kind->mapToScene(kind->boundingRect().center()).toPoint());
        QTRY_VERIFY(kind->property("highlighted").toBool());
        QTest::keyClick(menu, Qt::Key_Right);
        QTRY_VERIFY(popup(menu));
        menu = popup(menu); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* promote = namedItem(menu->contentItem(), QStringLiteral("window.promote")); QVERIFY(promote);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, promote->mapToScene(promote->boundingRect().center()).toPoint());
        QTRY_COMPARE(manager.model().window(floating)->kind, WindowKind::Workbench);
        QCOMPARE(manager.model().group(manager.model().groupForTab(first))->windowId, main);
        QCOMPARE(manager.model().group(manager.model().groupForTab(second))->windowId, floating);
    }

    void submenuQueriesCurrentStateWithoutLosingItsTarget_data()
    {
        QTest::addColumn<bool>("release");
        QTest::newRow("execute") << false;
        QTest::newRow("query-releases-workspace") << true;
    }
    void submenuQueriesCurrentStateWithoutLosingItsTarget()
    {
        QFETCH(bool, release);
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Target")});
        bool enabled = false, destroy = false;
        TabId executed;
        Command command;
        command.id = "test.dynamic"; command.title = "Dynamic";
        command.contextMenus = {{ContextMenuTarget::Tab, {"Runtime"}}};
        command.enabled = [&](const CommandContext&) { if (destroy) workspace.reset(); return enabled; };
        command.execute = [&](const CommandContext& context) { executed = context.tab; return true; };
        QVERIFY(manager.commands().add(command));
        command.id = "test.other"; command.contextMenus = {{ContextMenuTarget::Tab, {"Other"}}};
        command.enabled = [](const CommandContext&) { return false; };
        QVERIFY(manager.commands().add(command));
        QTRY_VERIFY(workspace->window(window));
        const QPointer<QQuickWindow> view(workspace->window(window));
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        dock->showContextMenu(CommandMenuSurface::Tab, manager.context(window), view->mapToGlobal(QPoint(80, 80)));
        QTRY_VERIFY(popup(view));
        auto* root = popup(view); QVERIFY(QTest::qWaitForWindowExposed(root));
        // Contributions use the same branch type ID; their paths distinguish
        // the two branches when live state is applied to retained rows.
        auto* branch = namedItem(root->contentItem(), QStringLiteral("ExtensionContextMenu")); QVERIFY(branch);
        QTest::keyClick(root, Qt::Key_End); QTest::keyClick(root, Qt::Key_Up);
        QTRY_VERIFY(branch->property("highlighted").toBool());
        QTest::keyClick(root, Qt::Key_Right);
        QTRY_VERIFY(popup(root));
        auto* child = popup(root); QVERIFY(QTest::qWaitForWindowExposed(child));
        auto* row = namedItem(child->contentItem(), QStringLiteral("test.dynamic")); QVERIFY(row);
        QVERIFY(!row->isEnabled());
        QTest::keyClick(child, Qt::Key_Escape); QTRY_VERIFY(!popup(root));
        enabled = true; destroy = release;
        QTest::keyClick(root, Qt::Key_Right);
        if (release) { QTRY_VERIFY(!workspace); QTRY_VERIFY(!view); return; }
        QTRY_VERIFY(popup(root));
        child = popup(root); QVERIFY(QTest::qWaitForWindowExposed(child));
        row = namedItem(child->contentItem(), QStringLiteral("test.dynamic")); QVERIFY(row);
        QTRY_VERIFY(row->isEnabled());
        QTest::mouseClick(child, Qt::LeftButton, Qt::NoModifier, row->mapToScene(row->boundingRect().center()).toPoint());
        QTRY_COMPARE(executed, tab);
        QVERIFY(manager.model().tab(tab));
    }

    void newTabTypesRefreshAndUseTheirButtonGroup()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto target = manager.addTab(window, {QStringLiteral("Target")});
        QVERIFY(manager.moveTab(target, manager.model().groupForTab(first), Placement::Right));
        const auto targetGroup = manager.model().groupForTab(target);
        bool allowed = false;
        GroupId executed;
        Command command;
        command.id = "test.create"; command.title = "New content";
        command.enabled = [&](const CommandContext& context) { return allowed && context.group == targetGroup; };
        command.execute = [&](const CommandContext& context) { executed = context.group; return true; };
        QVERIFY(manager.commands().add(std::move(command)));
        QVERIFY(manager.setTabCreationCommands("test.create", {"test.create"}));
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* group = dock->group(targetGroup); QVERIFY(group);
        auto* button = group->findChild<quick::ButtonItem*>("NewTabTypeButton"); QVERIFY(button);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* create = namedItem(menu->contentItem(), QStringLiteral("test.create")); QVERIFY(create);
        QVERIFY(!create->isEnabled());
        allowed = true;
        QVERIFY(manager.commands().setShortcut("test.create", QKeySequence("Ctrl+Alt+N")));
        QTRY_VERIFY(create->isEnabled());
        QCOMPARE(manager.context().tab, first);
        QTest::keyClick(menu, Qt::Key_Home); QTest::keyClick(menu, Qt::Key_Return);
        QTRY_COMPARE(executed, targetGroup);
        QTRY_VERIFY(!popup(view));
        QVERIFY(manager.model().tab(first)); QVERIFY(manager.model().tab(target));
    }

    void structureUpdatesRetainInputAndReleaseRetiredRows_data()
    {
        QTest::addColumn<bool>("branch");
        QTest::newRow("action") << false;
        QTest::newRow("open-submenu") << true;
    }
    void structureUpdatesRetainInputAndReleaseRetiredRows()
    {
        QFETCH(bool, branch);
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto retired = action("retired");
        if (branch) { retired.kind = MenuItemDescription::Kind::Submenu; retired.children = {action("child")}; }
        QVector<MenuItemDescription> items{action("keep"), retired};
        PopupMenu menu(defaultTheme());
        menu.setRefreshHandler([&] { return items; });
        QString invoked;
        connect(&menu, &PopupMenu::triggered, this, [&](const auto& item) { invoked = item.commandId; });
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), items));
        QTRY_VERIFY(popup(&window));
        auto* root = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(root));
        const QPointer<QQuickItem> keep(namedItem(root->contentItem(), QStringLiteral("keep")));
        const QPointer<QQuickItem> removed(namedItem(root->contentItem(), QStringLiteral("retired")));
        QVERIFY(keep); QVERIFY(removed);
        QPointer<quick::MenuEntry> entry;
        for (auto* candidate : menu.findChildren<quick::MenuEntry*>()) if (candidate->id() == "retired") entry = candidate;
        QVERIFY(entry);
        QTest::keyClick(root, branch ? Qt::Key_End : Qt::Key_Home);
        QPointer<QQuickWindow> child;
        if (branch) {
            QTest::keyClick(root, Qt::Key_Right);
            QTRY_VERIFY(popup(root));
            child = popup(root);
            QVERIFY(QTest::qWaitForWindowExposed(child));
        }
        items = {action("added"), action("keep")};
        menu.requestRefresh();
        QTRY_VERIFY(namedItem(root->contentItem(), QStringLiteral("added")));
        QCOMPARE(namedItem(root->contentItem(), QStringLiteral("keep")), keep.data());
        QTRY_VERIFY(!removed); QTRY_VERIFY(!entry); QTRY_VERIFY(!child);
        QVERIFY(root->isVisible());
        if (branch) QTest::keyClick(root, Qt::Key_End);
        // Inserting ahead of the selected action must not redirect Enter.
        QTest::keyClick(root, Qt::Key_Return);
        QTRY_COMPARE(invoked, QStringLiteral("keep"));
    }

    void repeatedContributionsKeepOneRowEachAcrossRefreshes()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        // A host contribution may repeat a built-in command in the same menu.
        QVector<MenuItemDescription> items{action("same"), action("same")};
        PopupMenu menu(defaultTheme());
        menu.setRefreshHandler([&] { return items; });
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), items));
        QTRY_VERIFY(popup(&window));
        auto* root = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(root));
        const auto rows = [root] {
            int count = 0;
            const std::function<void(QQuickItem*)> visit = [&](QQuickItem* item) {
                if (item->objectName() == QStringLiteral("same") && item->isVisible()) ++count;
                for (auto* child : item->childItems()) visit(child);
            };
            visit(root->contentItem());
            return count;
        };
        QCOMPARE(rows(), 2);
        for (const auto* marker : {"first", "second"}) {
            items.append(action(marker));
            menu.requestRefresh();
            QTRY_VERIFY(namedItem(root->contentItem(), QString::fromLatin1(marker)));
            QCOMPARE(rows(), 2);
        }
    }

    // Hover tips, as QToolTip shows them: a button's after the wake-up
    // delay, a tab's title at once while tips are awake, and none once the
    // pointer leaves.
    void hoverTipsFollowThePointer()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First tab")});
        const auto second = manager.addTab(window, {QStringLiteral("Second tab")});
        QTRY_VERIFY(workspace.window(window));
        const QPointer<QQuickWindow> view(workspace.window(window));
        view->resize(900, 500);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        const auto shownTip = [&]() -> QString {
            for (auto* candidate : QGuiApplication::topLevelWindows()) {
                auto* tip = qobject_cast<QQuickWindow*>(candidate);
                if (!tip || tip == view || !tip->isVisible() || tip->transientParent() != view) continue;
                QList<QQuickItem*> items{tip->contentItem()};
                while (!items.isEmpty()) {
                    auto* item = items.takeFirst();
                    if (const auto text = item->property("text"); text.isValid() && !text.toString().isEmpty()) return text.toString();
                    items += item->childItems();
                }
            }
            return {};
        };
        auto* create = view->contentItem()->findChild<quick::ButtonItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create);
        native_input::mouse(view.data(), create->mapToScene(create->boundingRect().center()).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("New tab"));
        QPointer<quick::TabBarItem> bar;
        for (auto* item : view->contentItem()->findChildren<quick::TabBarItem*>()) if (item->isVisible()) bar = item;
        QVERIFY(bar);
        const auto title = bar->controller().tabRect(1).center();
        native_input::mouse(view.data(), bar->mapToScene(QPointF(title)).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("Second tab"));
        // The dock below the strips has no tip.
        native_input::mouse(view.data(), QPoint(view->width() / 2, view->height() - 40));
        QTRY_VERIFY(shownTip().isEmpty());
        // A renamed tab's tip and a hidden icon reach the built strip.
        QVERIFY(bar->controller().labelContent(1)->icon.isNull() == false);
        QVERIFY(manager.renameTab(second, QStringLiteral("Renamed tab")));
        QVERIFY(manager.setTabIconVisible(second, false));
        QTRY_VERIFY(bar->controller().labelContent(1)->icon.isNull());
        native_input::mouse(view.data(), bar->mapToScene(QPointF(bar->controller().titleRect(1).center())).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("Renamed tab"));
    }
    // The command palette and window selector in Quick windows, as in
    // Widgets: typing filters, Enter runs the selected row, Esc closes, and
    // the selector starts on its own window.
    void palettesRunTheirChoiceFromTheKeyboard()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        int runs = 0;
        Command command;
        command.id = "test.palette"; command.title = "Palette target";
        command.execute = [&](const CommandContext&) { ++runs; return true; };
        QVERIFY(manager.commands().add(std::move(command)));
        const auto main = manager.createWindow();
        manager.addTab(main, {QStringLiteral("Main")});
        const auto floating = manager.createWindow(WindowKind::Floating);
        manager.addTab(floating, {QStringLiteral("Floating")});
        QTRY_VERIFY(workspace.window(main) && workspace.window(floating));
        auto* view = workspace.window(main);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        const auto panel = [](const QString& name) -> QQuickWindow* {
            for (auto* window : QGuiApplication::topLevelWindows())
                if (window->objectName() == name && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
            return nullptr;
        };
        manager.showCommandPalette(main);
        QTRY_VERIFY(panel("CommandPalette"));
        QPointer<QQuickWindow> palette(panel("CommandPalette"));
        QVERIFY(QTest::qWaitForWindowActive(palette));
        for (const char letter : QByteArrayLiteral("palette target")) QTest::keyClick(palette.data(), letter);
        QTRY_VERIFY(namedItem(palette->contentItem(), QStringLiteral("PanelRow/test.palette")));
        QTest::keyClick(palette.data(), Qt::Key_Return);
        QTRY_COMPARE(runs, 1);
        QTRY_VERIFY(!palette);
        manager.showCommandPalette(main);
        QTRY_VERIFY(panel("CommandPalette"));
        palette = panel("CommandPalette");
        QVERIFY(QTest::qWaitForWindowActive(palette));
        QTest::keyClick(palette.data(), Qt::Key_Escape);
        QTRY_VERIFY(!palette);
        QCOMPARE(runs, 1);
        manager.showWindowSelector(main);
        QTRY_VERIFY(panel("WindowSelector"));
        QPointer<QQuickWindow> selector(panel("WindowSelector"));
        QVERIFY(QTest::qWaitForWindowActive(selector));
        auto* floatingRow = namedItem(selector->contentItem(), QStringLiteral("PanelRow/") + floating.toString(QUuid::WithoutBraces));
        QVERIFY(floatingRow);
        // As the Widgets list, each window shows its kind's icon before its
        // title, which starts after it.
        auto* icon = namedItem(floatingRow, QStringLiteral("PanelRowIcon"));
        QVERIFY(icon && icon->isVisible() && icon->width() > 0);
        QQuickItem* title = nullptr;
        for (QList<QQuickItem*> items{floatingRow}; !items.isEmpty() && !title;) {
            auto* item = items.takeFirst();
            if (item->property("text").toString() == manager.windowCaption(floating)) title = item;
            items += item->childItems();
        }
        QVERIFY(title);
        QVERIFY(title->mapToItem(floatingRow, QPointF(title->property("leftPadding").toReal(), 0)).x() >= icon->x() + icon->width());
        QTest::keyClick(selector.data(), Qt::Key_Down);
        QTest::keyClick(selector.data(), Qt::Key_Return);
        QTRY_VERIFY(!selector);
        QTRY_COMPARE(manager.context().window, floating);
    }
};

QTEST_MAIN(QuickPopupMenuTest)
#include "quick_popup_menu_test.moc"
