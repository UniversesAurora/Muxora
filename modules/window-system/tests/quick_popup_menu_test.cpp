// SPDX-License-Identifier: MIT
// Popup menu input and lifetime. Dimensions: disabled/hidden/separator
// rows, keyboard cascades, outside capture, screen edge, owner destruction.
#include "quick/popup_menu.hpp"
#include <window_system/localization.hpp>
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/qml_scene_component.hpp"
#include "quick/rail_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/window_chrome_item.hpp"
#include "native_input.hpp"
#include "platform/keyboard_cues.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_tabs.hpp"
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
#include "support/test_main.hpp"
#include <functional>
#include <memory>
#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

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
    int presses = 0, keys = 0;
protected:
    void mousePressEvent(QMouseEvent* event) override { ++presses; event->accept(); }
    void keyPressEvent(QKeyEvent*) override { ++keys; }
};
QQuickItem* groupControl(QQuickWindow* view, const quick::GroupItem* group, const QString& name)
{
    if (!group) return nullptr;
    if (view) quick::arrangeItems(view->contentItem());
    for (auto* root : {static_cast<QQuickItem*>(const_cast<quick::GroupItem*>(group)), group->titlePlace()})
        if (auto* found = root ? namedItem(root, name) : nullptr) return found;
    return nullptr;
}
void makeStripCrowded(WindowManager& manager)
{
    auto appearance = manager.tabAppearance();
    appearance.minimumTabWidth = 360;
    manager.setTabAppearance(appearance);
}
// Opens the tab list of `tab`'s group.
QQuickWindow* openTabList(const WindowManager& manager, QuickWorkspace& workspace, WindowId window, TabId tab)
{
    auto* view = workspace.window(window);
    auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
    auto* group = dock ? dock->group(manager.model().groupForTab(tab)) : nullptr;
    QQuickItem* button = nullptr;
    if (!QTest::qWaitFor([&] { return (button = groupControl(view, group, QStringLiteral("TabListButton"))) && button->isVisible() && button->width() > 0; }))
        return nullptr;
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    if (!QTest::qWaitFor([&] { return popup(view); }) || !QTest::qWaitForWindowExposed(popup(view))) return nullptr;
    return popup(view);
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

    void keyboardSkipsUnavailableRowsAndPreservesPayload()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto disabled = action("disabled", false), hidden = action("hidden"), chosen = action("chosen");
        hidden.action.visible = false;
        chosen.action.checkable = true; chosen.action.checked = true;
        chosen.action.shortcut = "Ctrl+Shift+K"; chosen.arguments.insert("value", 42);
        MenuItemDescription separator; separator.kind = MenuItemDescription::Kind::Separator;
        for (const auto key : {Qt::Key_Down, Qt::Key_Home, Qt::Key_End}) {
            PopupMenu menu(defaultTheme());
            QString command; QVariantMap arguments;
            connect(&menu, &PopupMenu::triggered, this, [&](const auto& item) { command = item.commandId; arguments = item.arguments; });
            QSignalSpy closed(&menu, &PopupMenu::closed);
            QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {disabled, hidden, separator, chosen}));
            QTRY_VERIFY(popup(&window));
            auto* view = popup(&window);
            QTest::keyClick(view, key);
            QTest::keyClick(view, Qt::Key_Return);
            QTRY_COMPARE(command, QString("chosen"));
            QCOMPARE(arguments.value("value").toInt(), 42);
            QTRY_COMPARE(closed.count(), 1);
            QTRY_VERIFY(!popup(&window));
        }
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
        QVERIFY(!entry("deep"));
        QTest::keyClick(first, Qt::Key_Down);
        QVERIFY(entry("deep"));
        QVERIFY(!entry("new-leaf"));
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

#ifdef Q_OS_WIN
    // The menus of the bar stay for the next time, and Windows brings a window
    // back to where it was among the others.
    void submenuIsAboveItsMenuEachTime()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto branch = action("branch"); branch.kind = MenuItemDescription::Kind::Submenu;
        branch.children = {action("leaf")};
        auto root = action("root"); root.kind = MenuItemDescription::Kind::Submenu;
        root.children = {branch};
        PopupMenu menu(defaultTheme());
        auto* bar = menu.createMenuBar(window.contentItem(), {root});
        bar->setSize({600, bar->implicitHeight()});
        auto* button = namedItem(bar, QStringLiteral("root")); QVERIFY(button);
        for (int round = 0; round < 3; ++round) {
            QVERIFY(QMetaObject::invokeMethod(button, "click"));
            QTRY_VERIFY(popup(&window));
            auto* outer = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(outer));
            QTest::keyClick(outer, Qt::Key_Home);
            QTest::keyClick(outer, Qt::Key_Right);
            QTRY_VERIFY(popup(outer));
            auto* inner = popup(outer); QVERIFY(QTest::qWaitForWindowExposed(inner));
            auto* below = reinterpret_cast<HWND>(inner->winId());
            while (below && below != reinterpret_cast<HWND>(outer->winId())) below = GetWindow(below, GW_HWNDNEXT);
            QVERIFY2(below, "The submenu lies below its menu");
            outer->raise(); // as Windows does with a window that is clicked
            menu.dismiss();
            QTRY_VERIFY(!popup(&window) && !inner->isVisible());
        }
    }

    // Windows shows a window again with the picture it had when it was hidden.
    void aMenuThatOpensAgainDoesNotShowWhatItHadBefore()
    {
        const auto onScreen = [](QWindow* menu) {
            DWORD cloaked = 0;
            const auto got = DwmGetWindowAttribute(reinterpret_cast<HWND>(menu->winId()), DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            return SUCCEEDED(got) && !cloaked;
        };
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto root = action("root"); root.kind = MenuItemDescription::Kind::Submenu;
        root.children = {action("leaf")};
        PopupMenu menu(defaultTheme());
        auto* bar = menu.createMenuBar(window.contentItem(), {root});
        bar->setSize({600, bar->implicitHeight()});
        auto* button = namedItem(bar, QStringLiteral("root")); QVERIFY(button);
        for (int round = 0; round < 2; ++round) {
            QVERIFY(QMetaObject::invokeMethod(button, "click"));
            QTRY_VERIFY(popup(&window));
            auto* opened = popup(&window);
            QTRY_VERIFY(onScreen(opened));
            menu.dismiss();
            QTRY_VERIFY(!opened->isVisible());
            QVERIFY(!onScreen(opened));
        }
    }
#endif

    // Windows keeps a window that takes no focus off the taskbar and Alt+Tab.
    void aMenuLeavesTheFlagsOfItsWindowAlone()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto flags = window.flags();
        PopupMenu menu(defaultTheme());
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {action("item")}));
        QTRY_VERIFY(popup(&window));
        QCOMPARE(window.flags(), flags);
        menu.dismiss();
        QTRY_VERIFY(!popup(&window));
        QCOMPARE(window.flags(), flags);
    }

    void aClickOpensASubmenuAndChoosesNothingInIt()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto branch = action("branch"); branch.kind = MenuItemDescription::Kind::Submenu;
        branch.children = {action("leaf"), action("other leaf")};
        PopupMenu menu(defaultTheme());
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {action("item"), branch}));
        QTRY_VERIFY(popup(&window));
        auto* outer = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(outer));
        auto* row = namedItem(outer->contentItem(), QStringLiteral("branch")); QVERIFY(row);
        native_input::mouse(outer, row->mapToScene(row->boundingRect().center()).toPoint(), true);
        QTRY_VERIFY(popup(outer));
        auto* inner = popup(outer); QVERIFY(QTest::qWaitForWindowExposed(inner));
        QVERIFY(row->property("lit").toBool());
        for (const auto* id : {"leaf", "other leaf"})
            QVERIFY(!namedItem(inner->contentItem(), QString::fromLatin1(id))->property("lit").toBool());
        // The keys go on from there.
        QTest::keyClick(inner, Qt::Key_Right);
        QTRY_VERIFY(namedItem(inner->contentItem(), QStringLiteral("leaf"))->property("lit").toBool());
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

    // A menu that fades away takes neither the next click nor the next key.
    void leavingMenusTakeNoInput()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        InputItem input(window.contentItem()); input.setPosition({20, 300}); input.setSize({150, 60});
        input.setFocus(true);
        PopupMenu menu(defaultTheme()); QSignalSpy closed(&menu, &PopupMenu::closed);
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {action("item")}));
        QTRY_VERIFY(popup(&window));
        QTest::keyClick(&window, Qt::Key_Escape);
        QVERIFY(!menu.isOpen());
        QCOMPARE(input.keys, 0);
        QTest::keyClick(&window, Qt::Key_A);
        QCOMPARE(input.keys, 1);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, {80, 330});
        QCOMPARE(input.presses, 1);
        QVERIFY(popup(&window)); // or it was gone already and all this shows nothing
        QTRY_COMPARE(closed.count(), 1);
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

    // A menu dropped from a trigger keeps to it on the trigger's screen: in
    // the work area's corner its right edge meets the trigger's above it,
    // elsewhere its left edge does below it.
    void droppedMenusKeepToTheirTrigger()
    {
        QQuickWindow window;
        window.resize(320, 200); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto area = window.screen()->availableGeometry();
        const QRect corner(area.right() - 50, area.bottom() - 30, 30, 24);
        const QRect open(area.left() + 20, area.top() + 20, 30, 24);
        for (const auto& trigger : {corner, open}) {
            PopupMenu menu(defaultTheme());
            QVERIFY(menu.open(window.contentItem(), trigger, {action("First command"), action("Second command")}));
            QTRY_VERIFY(popup(&window));
            auto* shown = popup(&window);
            QVERIFY(QTest::qWaitForWindowExposed(shown));
            if (trigger == corner) QTRY_COMPARE(menuArea(shown).bottomRight(), QPoint(trigger.right(), trigger.top() - 1));
            else QTRY_COMPARE(menuArea(shown).topLeft(), trigger.bottomLeft() + QPoint(0, 1));
            QVERIFY(area.contains(menuArea(shown)));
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
        QTRY_VERIFY(available.contains(menuArea(view)));
        QTest::keyClick(view, Qt::Key_End); QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(command, QString("99"));
    }

    void workspaceMenusKeepSelectionAndCloseTheCapturedTab_data()
    {
        QTest::addColumn<int>("source");
        QTest::newRow("tab-strip") << 0;
        QTest::newRow("sidebar") << 1;
        QTest::newRow("peek-header") << 2;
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
        if (source) QVERIFY(manager.moveTabToEdgeBar(target, window, Edge::Left));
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
            quick::GroupItem* group = nullptr;
            QTRY_VERIFY((group = dock->group(manager.model().groupForTab(target))));
            QTRY_VERIFY([&] { quick::arrangeItems(view->contentItem()); auto* item = test::tabItem(group, target); return item && item->isVisible() && item->opacity() == 1.0; }());
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, target)));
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

    void tabListActionsFollowTheTabAcrossReordering_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::newRow("activate") << QString{};
        QTest::newRow("close") << QStringLiteral("close");
    }
    void tabListActionsFollowTheTabAcrossReordering()
    {
        QFETCH(QString, operation);
        WindowManager manager;
        makeStripCrowded(manager);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("List"), QSize(480, 300)});
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto target = manager.addTab(window, {QStringLiteral("Target & title")});
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window); QVERIFY(view);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* menu = openTabList(manager, workspace, window, target); QVERIFY(menu);
        auto* row = namedItem(menu->contentItem(), target.toString(QUuid::WithoutBraces)); QVERIFY(row);
        QVERIFY(manager.reorderTab(target, false));
        if (!operation.isEmpty()) {
            native_input::mouse(menu, row->mapToScene(row->boundingRect().center()).toPoint());
            row = namedItem(row, operation); QVERIFY(row);
            QTRY_VERIFY(row->isVisible());
        }
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
            row->mapToScene(row->boundingRect().center()).toPoint());
        QTRY_VERIFY(!popup(view));
        if (operation == "close") QTRY_VERIFY(!manager.model().tab(target));
        else QTRY_COMPARE(manager.context().tab, target);
        QVERIFY(manager.model().tab(first));
    }

    // The list of an overflowing strip holds every tab in the strip's order,
    // the scrolled-away ones too; a row shows its close action only under the
    // pointer, and closing from it closes that tab and the list.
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
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(manager.model().groupForTab(tabs[0]))));
        QTRY_VERIFY([&] {
            auto* strip = groupControl(view, group, QStringLiteral("TabStrip"));
            auto* bar = strip ? strip->property("bar").value<QQuickItem*>() : nullptr;
            auto* flow = bar ? bar->property("flow").value<QQuickItem*>() : nullptr;
            return flow && flow->property("range").toDouble() > 0;
        }());
        auto* menu = openTabList(manager, workspace, window, tabs[0]); QVERIFY(menu);
        qreal previous = -1;
        for (const auto tab : tabs) {
            auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces)); QVERIFY(row);
            const auto top = row->mapToScene(QPointF()).y();
            QVERIFY(top > previous); previous = top;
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
    void tabListUnsticksWithoutActivatingOrClosing()
    {
        WindowManager manager;
        makeStripCrowded(manager);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Unstick"), QSize(480, 300)});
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
        QVERIFY(manager.activateTab(plain));

        auto* menu = openTabList(manager, workspace, window, moving); QVERIFY(menu);
        const auto unstick = QCoreApplication::translate("WindowSystem", "Unstick tab");
        for (const auto tab : {moving, other, plain}) {
            auto* row = namedItem(menu->contentItem(), tab.toString(QUuid::WithoutBraces)); QVERIFY(row);
            auto* button = namedItem(row, QStringLiteral("unstick"));
            QCOMPARE(bool(button), tab != plain);
            if (!button) continue;
            QVERIFY(button->isVisible()); QCOMPARE(button->property("tip").toString(), unstick);
            QCOMPARE(QAccessible::queryAccessibleInterface(button)->text(QAccessible::Name), unstick);
        }
        QVERIFY(clickRowAction(menu, moving, QStringLiteral("unstick")));
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!manager.isTabSticky(moving)); QVERIFY(manager.isTabSticky(other));
        QCOMPARE(manager.model().group(group)->activeTab, plain);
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
        makeStripCrowded(manager);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Close race"), QSize(480, 300)});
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
        makeStripCrowded(manager);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Toggle"), QSize(480, 300)});
        const auto tab = manager.addTab(window, {QStringLiteral("One")});
        manager.addTab(window, {QStringLiteral("Two")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(manager.model().groupForTab(tab))));
        QQuickItem* button = nullptr;
        QTRY_VERIFY((button = groupControl(view, group, QStringLiteral("TabListButton"))) && button->isVisible() && button->width() > 0);
        const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
        native_input::mouse(view, point, true);
        QTRY_VERIFY(popup(view));
        QVERIFY(!menuArea(popup(view)).contains(view->mapToGlobal(point)));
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
        makeStripCrowded(manager);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Active mark"), QSize(480, 300)});
        QVector<TabId> tabs;
        for (int index = 0; index < 3; ++index) tabs << manager.addTab(window, {QStringLiteral("Entry %1").arg(index)});
        QVERIFY(manager.setTabColor(tabs[1], QStringLiteral("red")));
        QVERIFY(manager.activateTab(tabs[1]));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* menu = openTabList(manager, workspace, window, tabs[0]);
        QVERIFY(menu);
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
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(manager.model().groupForTab(tab))));
        QTRY_VERIFY([&] { quick::arrangeItems(view->contentItem()); auto* item = test::tabItem(group, tab); return item && item->isVisible() && item->opacity() == 1.0; }());
        QVERIFY(manager.commands().add(std::move(command)));
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(group, tab)));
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
        quick::GroupItem* group = nullptr;
        QTRY_VERIFY((group = dock->group(targetGroup)));
        QQuickItem* button = nullptr;
        QTRY_VERIFY((button = groupControl(view, group, QStringLiteral("NewTabButton"))) && button->isVisible());
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        const auto create = [&] { return namedItem(view->contentItem(), QStringLiteral("test.create")); };
        QTRY_VERIFY(create());
        QVERIFY(!create()->isEnabled());
        allowed = true;
        QVERIFY(manager.commands().setShortcut("test.create", QKeySequence("Ctrl+Alt+N")));
        QTRY_VERIFY(create() && create()->isEnabled());
        QCOMPARE(manager.context().tab, first);
        QTest::keyClick(view, Qt::Key_Down); QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(executed, targetGroup);
        QTRY_VERIFY(!create());
        QVERIFY(manager.model().tab(first)); QVERIFY(manager.model().tab(target));

        // The window may go while the menu is open.
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(create());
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

    // The window selector starts on its own window. The command palette and
    // the selector's filter are in floating-panel.
    // With a list in a window of its own, which Windows sends the pointer to.
    void popUpButtonFollowsThePress()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import GlassUi; Item { width: 300; height: 200; ComboBox { objectName: 'combo'; x: 40; y: 80; model: ['First', 'Second', 'Third'] } }", QUrl());
        std::unique_ptr<QQuickItem> page(qobject_cast<QQuickItem*>(component.create()));
        QVERIFY2(page, qPrintable(component.errorString()));
        QQuickWindow window;
        window.resize(300, 200);
        page->setParentItem(window.contentItem());
        window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto* combo = namedItem(page.get(), QStringLiteral("combo"));
        const auto current = [&] { return combo->property("currentIndex").toInt(); };
        const auto row = [&](const QString& text) {
            QList<QQuickItem*> items{popup(&window)->contentItem()};
            while (!items.isEmpty()) {
                auto* item = items.takeFirst();
                if (item->property("text") == text && item->inherits("QQuickItemDelegate")) return item;
                items += item->childItems();
            }
            return static_cast<QQuickItem*>(nullptr);
        };
        const auto middle = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };
        using native_input::Button;

        // The press that closes the list is over by the time of the next one.
        native_input::mouse(&window, middle(combo), Button::Click);
        QTRY_VERIFY(popup(&window));
        QVERIFY(QTest::qWaitForWindowExposed(popup(&window)));
        native_input::mouse(&window, {5, 5}, Button::Click);
        QTRY_VERIFY(!popup(&window));

        native_input::mouse(&window, middle(combo), Button::Press);
        QTRY_VERIFY(popup(&window));
        QVERIFY(QTest::qWaitForWindowExposed(popup(&window)));
        QTRY_VERIFY(row("Third"));
        QTest::qWait(250); // A shorter press is a click, however far it goes.
        native_input::mouse(popup(&window), middle(row("Second")), Button::Untouched);
        native_input::mouse(popup(&window), middle(row("Third")), Button::Untouched);
        QTRY_VERIFY(row("Third")->property("lit").toBool());
        native_input::mouse(popup(&window), middle(row("Third")), Button::Release);
        QTRY_COMPARE(current(), 2);
        QTRY_VERIFY(!popup(&window));

        // A hand that shakes makes no stroke of a click.
        native_input::mouse(&window, middle(combo), Button::Press);
        QTRY_VERIFY(popup(&window));
        native_input::mouse(&window, middle(combo) + QPoint(4, 3), Button::Release);
        native_input::mouse(popup(&window), middle(row("First")), Button::Click);
        QTRY_COMPARE(current(), 0);
        QTRY_VERIFY(!popup(&window));
    }

    void menuFollowsThePressThatOpenedIt()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto branch = action("branch"); branch.kind = MenuItemDescription::Kind::Submenu;
        branch.children = {action("leaf")};
        auto root = action("root"); root.kind = MenuItemDescription::Kind::Submenu;
        root.children = {action("first"), branch};
        PopupMenu menu(defaultTheme());
        QSignalSpy triggered(&menu, &PopupMenu::triggered);
        auto* bar = menu.createMenuBar(window.contentItem(), {root});
        bar->setSize({600, bar->implicitHeight()});
        const auto middle = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };
        using native_input::Button;
        native_input::mouse(&window, middle(namedItem(bar, QStringLiteral("root"))), Button::Press);
        QTRY_VERIFY(popup(&window));
        auto* outer = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(outer));
        native_input::mouse(outer, middle(namedItem(outer->contentItem(), QStringLiteral("branch"))), Button::Untouched);
        QTRY_VERIFY(popup(outer));
        auto* inner = popup(outer); QVERIFY(QTest::qWaitForWindowExposed(inner));
        auto* leaf = namedItem(inner->contentItem(), QStringLiteral("leaf")); QVERIFY(leaf);
        native_input::mouse(inner, middle(leaf), Button::Untouched);
        QTRY_VERIFY(leaf->property("lit").toBool());
        native_input::mouse(inner, middle(leaf), Button::Release);
        QTRY_COMPARE(triggered.count(), 1);
        QCOMPARE(triggered.first().first().value<MenuItemDescription>().id, QString("leaf"));
        QTRY_VERIFY(!popup(&window));
    }

    void holdingShiftTurnsAnItemIntoItsAlternate()
    {
        QQuickWindow window;
        window.resize(600, 400); window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto remove = action("remove");
        remove.alternateId = "purge";
        remove.alternateAction.title = "remove without a way back";
        PopupMenu menu(defaultTheme());
        QSignalSpy triggered(&menu, &PopupMenu::triggered);
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(50, 50)), {action("other"), remove}));
        QTRY_VERIFY(popup(&window));
        auto* shown = popup(&window); QVERIFY(QTest::qWaitForWindowExposed(shown));
        auto* row = namedItem(shown->contentItem(), QStringLiteral("remove")); QVERIFY(row);
        const auto title = [row] { return row->property("text").toString(); };
        const qreal width = row->width();
        QTest::keyPress(shown, alternateKey);
        QCOMPARE(title(), QString("remove without a way back"));
        QTest::keyRelease(shown, alternateKey);
        QCOMPARE(title(), QString("remove"));
        QTest::keyPress(shown, alternateKey, alternateModifier);
        QCOMPARE(row->width(), width);
        QTest::mouseClick(shown, Qt::LeftButton, alternateModifier, row->mapToScene(row->boundingRect().center()).toPoint());
        QTRY_COMPARE(triggered.count(), 1);
        QCOMPARE(triggered.first().first().value<MenuItemDescription>().commandId, QString("purge"));
        QTest::keyRelease(&window, alternateKey);
    }

    void theWindowSelectorStartsOnItsOwnWindow()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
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
        manager.showWindowSelector(main);
        QTRY_VERIFY(panel("WindowSelector"));
        QPointer<QQuickWindow> selector(panel("WindowSelector"));
        QVERIFY(QTest::qWaitForWindowActive(selector));
        QTest::keyClick(selector.data(), Qt::Key_Down);
        QTest::keyClick(selector.data(), Qt::Key_Return);
        QTRY_VERIFY(!selector);
        QTRY_COMPARE(manager.context().window, floating);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickPopupMenuTest, "quick-popup-menu", Gui)
#include "quick_popup_menu_test.moc"
