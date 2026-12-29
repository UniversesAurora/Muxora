// SPDX-License-Identifier: MIT
// The command menus as their descriptions give them: the application tree,
// its top-level menus, host menu specs and directional families, explicit
// menuPath placement while unpathed commands stay out of menus, the state
// each row shows, the tab, pane, group, folder and tab bar menus, the
// floating window's local menus, the window list and the tab appearance
// toggles. How the Quick menus show them is in menu-structure.
#include "translation_checks.hpp"
#include "commands/menu_definition.hpp"
#include "commands/menu_description.hpp"
#include "commands/tab_presentation_commands.hpp"
#include <window_system/window_manager.hpp>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

namespace {
const MenuItemDescription* menuAt(const QVector<MenuItemDescription>& items, const QStringList& path)
{
    for (const auto& item : items) {
        if (item.kind == MenuItemDescription::Kind::Submenu && item.path == path) return &item;
        if (const auto* found = menuAt(item.children, path)) return found;
    }
    return nullptr;
}
const MenuItemDescription* itemWithId(const QVector<MenuItemDescription>& items, const QString& id)
{
    for (const auto& item : items) {
        if (item.id == id) return &item;
        if (const auto* found = itemWithId(item.children, id)) return found;
    }
    return nullptr;
}
QStringList ids(const QVector<MenuItemDescription>& items, bool visibleOnly = true)
{
    QStringList result;
    for (const auto& item : items)
        if ((!visibleOnly || item.action.visible) && !item.commandId.isEmpty()
            && item.kind != MenuItemDescription::Kind::Window && item.kind != MenuItemDescription::Kind::TabColor)
            result.append(item.commandId);
    return result;
}
void walk(const QVector<MenuItemDescription>& items, QHash<QString, int>& occurrences)
{
    for (const auto& item : items) {
        if (!item.commandId.isEmpty() && item.kind != MenuItemDescription::Kind::TabColor
            && item.kind != MenuItemDescription::Kind::Window)
            ++occurrences[item.commandId];
        if (item.kind == MenuItemDescription::Kind::Submenu && !item.commandId.isEmpty()) continue;
        walk(item.children, occurrences);
    }
}
void verifySeparators(const QVector<MenuItemDescription>& items)
{
    bool previousSeparator = true;
    bool any = false;
    for (const auto& item : items) if (item.action.visible) {
        const bool separator = item.kind == MenuItemDescription::Kind::Separator;
        QVERIFY(!separator || !previousSeparator);
        previousSeparator = separator;
        any = true;
        if (!item.children.isEmpty()) verifySeparators(item.children);
    }
    QVERIFY(!any || !previousSeparator);
}
void contributeApplicationCommands(WindowManager& manager)
{
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(manager.commands().addMenu({{"terminal"}, "终端(&T)", 40}));
    QVERIFY(manager.commands().addMenu({{"server"}, "服务器(&S)", 50}));
    for (const auto& command : QVector<Command>{
        {"application.exit", "退出", "file", {}, {}, run, {"file"}, 100},
        {"help.about", "关于宿主", "help", {}, {}, run, {"help"}, 10},
        {"layout.reset", "重置布局", "layout", {}, {}, run, {"file"}, 45},
        {"layout.save", "保存布局", "file", QKeySequence("Ctrl+S"), {}, run, {"file"}, 40},
        {"host.newTab", "新建工作区标签", "file", {}, {}, run, {"file"}, 5},
        {"edit.copy", "复制", "edit", {}, {}, run, {"edit"}, 10},
        {"terminal.reconnect", "重新连接", "terminal", {}, {}, run, {"terminal"}, 10},
        {"server.connect", "连接…", "server", {}, {}, run, {"server"}, 10}})
        QVERIFY(manager.commands().add(command));
}
CommandActionDescription stateOf(WindowManager& manager, const QString& id, WindowId window)
{
    return describeCommandAction(&manager, id, manager.context(window)).value_or(CommandActionDescription{});
}
} // namespace

class MenuDescriptionsTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); }
    void applicationTreeUsesCleanTopLevelMenusAndOmitsUnpathedCommands();
    void directionalFamiliesHaveAConsistentOrder();
    void groupContextMenusDoNotPretendToOperateOnASingleTab();
    void contributionsFollowTheirPathOrderAndMenuSpecs();
    void contributionsLeaveOutAlternatesAndWhatDoesNotApply();
    void wheelRowsStayInTheMenuWithOneRow();
    void rowsFollowChecksPinsAndTheirOwnWindow();
    void tabAndPaneMenusKeepTheirScopeAndGroups();
    void floatingMenusAreLocalAndFilterWorkbenchActions();
    void windowListGroupsFamiliesAtTheEnd();
    void tabAppearanceTogglesAreCheckedAndOutsideMainMenu_data();
    void tabAppearanceTogglesAreCheckedAndOutsideMainMenu();
    void tabBarMenusOfferTheirOwnKindOfBar_data();
    void tabBarMenusOfferTheirOwnKindOfBar();
    void tabFolderMenuOffersIconChoicesAndUpdatesSelection();
    void tabListMenuUsesContentSymbols();
    void paneSymbolOverridesContentSymbolAndIsNotSaved();
    void tabCreationMenuCarriesAndUpdatesCommandIcons();
    void fileMenuBeginsWithNewTabsAndEndsWithExit();
    void windowFamilyCommandsRequireEligibleTargets();
};

void MenuDescriptionsTest::applicationTreeUsesCleanTopLevelMenusAndOmitsUnpathedCommands()
{
    WindowManager manager;
    contributeApplicationCommands(manager);
    const auto window = manager.createWindow(); manager.addTab(window, TabOptions{"One", "label", {}});
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    QStringList roots;
    for (const auto& item : tree) if (item.action.visible) roots.append(item.id);
    QCOMPARE(roots, (QStringList{"file", "edit", "view", "terminal", "server", "window", "help"}));
    QCOMPARE(ids(menuAt(tree, {"file"})->children),
        (QStringList{"host.newTab", "window.new", "layout.save", "layout.reset",
            "window.settings", "preferences.openKeyboardShortcuts", "workspace.closeTab", "window.close", "application.exit"}));
    QCOMPARE(ids(menuAt(tree, {"edit"})->children), QStringList{"edit.copy"});
    QCOMPARE(ids(menuAt(tree, {"view"})->children),
        (QStringList{"workbench.showCommandPalette", "workbench.action.zoomIn", "workbench.action.zoomOut",
            "workbench.action.zoomReset", "window.toolbars.toggle", "window.statusBar.toggle",
            "window.tabBars.toggle", "window.sideBars.toggle", "window.fullscreen.toggle",
            "window.fullscreen.group", "window.fullscreen.pane", "window.zen.toggle", "window.fullscreen.exit"}));
    QCOMPARE(manager.commands().find("window.settings")->title, QStringLiteral("设置"));
    QHash<QString, int> occurrences;
    walk(tree, occurrences); verifySeparators(tree);
    const auto declarations = declaredMenuCommands(CommandMenuSurface::Application);
    QCOMPARE(QSet<QString>(declarations.cbegin(), declarations.cend()).size(), declarations.size());
    for (const auto& id : declarations) QCOMPARE(occurrences.value(id), 1);
    for (auto count : occurrences) QCOMPARE(count, 1);
    // Built-in unpathed commands stay registered in the command catalog for
    // palette/shortcuts/Lua, without entering the main menu.
    for (const auto* omitted : {"presentation.toggleIcons", "window.toolbar.move", "tab.color.set",
                                "group.sort.alphabeticalAscending", "tabFolder.new", "runCommands"}) {
        QVERIFY2(manager.commands().find(QString::fromLatin1(omitted)), omitted);
        QCOMPARE(occurrences.value(QString::fromLatin1(omitted)), 0);
    }
    QVERIFY(!menuAt(tree, {"extensions"}));
    QVERIFY(!menuAt(tree, {"file", "extensions"}));
}

void MenuDescriptionsTest::directionalFamiliesHaveAConsistentOrder()
{
    WindowManager manager; const auto window = manager.createWindow();
    manager.addTab(window, TabOptions{"One", "label", {}});
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto captured = manager.context(window);
    const auto tabMenu = describeContextMenu(CommandMenuSurface::Tab, &manager, captured);
    const auto groupMenu = describeContextMenu(CommandMenuSurface::Group, &manager, captured);
    const auto paneMenu = describeContextMenu(CommandMenuSurface::Pane, &manager, captured);
    const auto folderMenu = describeContextMenu(CommandMenuSurface::TabFolder, &manager, captured);

    const auto hasDirections = [](const QVector<MenuItemDescription>& items, const QString& prefix) {
        QStringList found;
        for (const auto& id : ids(items, false))
            if (id.startsWith(prefix)) found.append(id);
        return found == QStringList{prefix + "left", prefix + "right", prefix + "up", prefix + "down"};
    };
    QVERIFY(hasDirections(menuAt(tree, {"window", "splitPane"})->children, "pane.split."));
    QVERIFY(hasDirections(menuAt(tree, {"window", "moveTab"})->children, "workspace.moveTabToGroup."));
    QVERIFY(hasDirections(menuAt(tree, {"window", "tabGroup"})->children, "workspace.splitGroup."));
    QVERIFY(hasDirections(menuAt(tree, {"window", "focusPane"})->children, "pane.focus."));
    QVERIFY(hasDirections(menuAt(tree, {"window", "focusPane"})->children, "workspace.focusGroup."));
    QVERIFY(hasDirections(itemWithId(tabMenu, "tab.move")->children, "workspace.moveTabToGroup."));
    QVERIFY(hasDirections(itemWithId(tabMenu, "tab.sidebar")->children, "workspace.hideToEdge."));
    QVERIFY(hasDirections(itemWithId(groupMenu, "group.create")->children, "workspace.splitGroup."));
    QVERIFY(hasDirections(itemWithId(paneMenu, "pane.split")->children, "pane.split."));
    QVERIFY(hasDirections(itemWithId(paneMenu, "pane.move")->children, "pane.swap."));
    QVERIFY(hasDirections(itemWithId(folderMenu, "tabFolder.move")->children, "tabFolder.move."));
    QVERIFY(hasDirections(itemWithId(folderMenu, "tabFolder.convert")->children, "tabFolder.convertToGroup."));
}

void MenuDescriptionsTest::groupContextMenusDoNotPretendToOperateOnASingleTab()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto first = manager.addTab(window, TabOptions{"First", "label", {}});
    manager.addTab(window, TabOptions{"Second", "label", {}});
    const auto menu = describeContextMenu(CommandMenuSurface::Group, &manager, manager.context(window));
    QHash<QString, int> occurrences; walk(menu, occurrences);
    for (const auto* id : {"group.close", "group.convertToTab", "group.moveIntoTab", "group.moveToGroup", "group.swap", "group.merge",
                           "workspace.splitGroup.left", "workspace.splitGroup.right", "workspace.splitGroup.up", "workspace.splitGroup.down"})
        QCOMPARE(occurrences.value(QString::fromLatin1(id)), 1);
    for (const auto* id : {"workspace.closeTab", "tab.rename", "tab.color.set", "tab.convertToGroup", "workspace.pinTab", "pane.close"})
        QCOMPARE(occurrences.value(QString::fromLatin1(id)), 0);
    for (auto count : occurrences) QCOMPARE(count, 1);
    const auto declared = declaredMenuCommands(CommandMenuSurface::Group);
    QCOMPARE(QSet<QString>(declared.cbegin(), declared.cend()).size(), declared.size());
    verifySeparators(menu); QVERIFY(manager.model().tab(first));
}

// A path places a contribution and its order sorts it; addMenu declares host
// top-level menus, submenus and separators; commands without a menuPath stay
// out of the main menu while remaining in the registry.
void MenuDescriptionsTest::contributionsFollowTheirPathOrderAndMenuSpecs()
{
    WindowManager manager;
    const auto window = manager.createWindow(); manager.addTab(window, TabOptions{"One", "label", {}});
    const auto before = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(manager.commands().addMenu({{"custom"}, "自定义(&C)", 45}));
    QVERIFY(manager.commands().addMenu({{"custom"}, {}, 20}));
    QVERIFY(manager.commands().add({"extension.last", "Late last", "file", {}, {}, run, {"view", "诊断"}, 30}));
    QVERIFY(manager.commands().add({"extension.first", "Late first", "tools", {}, {}, run, {"view", "诊断"}, 10}));
    QVERIFY(manager.commands().add({"custom.a", "Alpha", "custom", {}, {}, run, {"custom"}, 10}));
    QVERIFY(manager.commands().add({"custom.b", "Bravo", "custom", {}, {}, run, {"custom"}, 30}));
    QVERIFY(manager.commands().add({"unpathed.view", "Unpathed view", "view", {}, {}, run}));
    QVERIFY(manager.commands().add({"unpathed.other", "Unpathed other", "远程管理", {}, {}, run}));
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto* diagnostics = menuAt(tree, {"view", "诊断"}); QVERIFY(diagnostics);
    QCOMPARE(ids(diagnostics->children), (QStringList{"extension.first", "extension.last"}));
    const auto* custom = menuAt(tree, {"custom"}); QVERIFY(custom);
    QCOMPARE(custom->id, QStringLiteral("custom"));
    QCOMPARE(custom->action.title, QStringLiteral("自定义(&C)"));
    QCOMPARE(ids(custom->children), (QStringList{"custom.a", "custom.b"}));
    QCOMPARE(custom->children.at(1).kind, MenuItemDescription::Kind::Separator);
    QVERIFY(custom->children.at(1).action.visible);
    QVERIFY(!menuAt(tree, {"view", "extensions"}));
    QVERIFY(!menuAt(tree, {"extensions"}));
    QCOMPARE(ids(menuAt(tree, {"file"})->children), ids(menuAt(before, {"file"})->children));
    QHash<QString, int> occurrences; walk(tree, occurrences);
    QCOMPARE(occurrences.value("unpathed.view"), 0);
    QCOMPARE(occurrences.value("unpathed.other"), 0);
    QVERIFY(manager.commands().find("unpathed.view") && manager.commands().find("unpathed.other"));
    for (auto count : occurrences) QCOMPARE(count, 1);
    verifySeparators(tree);
    QHash<QString, int> again; walk(describeApplicationMenu(CommandMenuSurface::Application, &manager, window), again);
    QCOMPARE(again, occurrences);
}

// A command that takes another's place while a key is held is not listed as
// well, and one that has no meaning where the menu is stays out of it.
void MenuDescriptionsTest::contributionsLeaveOutAlternatesAndWhatDoesNotApply()
{
    WindowManager manager;
    const auto window = manager.createWindow(); manager.addTab(window, TabOptions{"One", "label", {}});
    const auto run = [](const CommandContext&) { return true; };
    bool applies = false;
    QVERIFY(manager.commands().add({.id = "item.purge", .title = "Purge", .category = "items", .execute = run, .menuPath = {"items"}}));
    QVERIFY(manager.commands().add({.id = "item.remove", .title = "Remove", .category = "items", .execute = run, .menuPath = {"items"}, .alternate = "item.purge"}));
    QVERIFY(manager.commands().add({.id = "item.fetch", .title = "Fetch", .category = "items", .execute = run, .menuPath = {"items"},
                                    .visible = [&](const CommandContext&) { return applies; }}));
    const auto shown = [&] {
        QStringList names;
        const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
        for (const auto& item : menuAt(tree, {"items"})->children)
            if (item.action.visible) names << item.id + (item.alternateId.isEmpty() ? QString() : '/' + item.alternateId);
        return names;
    };
    QCOMPARE(shown(), QStringList{"item.remove/item.purge"});
    applies = true;
    QCOMPARE(shown(), (QStringList{"item.fetch", "item.remove/item.purge"}));
}

// With one row again, opening rows with the wheel keeps its mark in the menu
// but cannot be chosen.
void MenuDescriptionsTest::wheelRowsStayInTheMenuWithOneRow()
{
    WindowManager manager; const auto window = manager.createWindow();
    manager.addTab(window, TabOptions{"One", "label", {}});
    const auto wheel = [&] { return stateOf(manager, "presentation.toggleWheelExpandRows", window); };
    QVERIFY(manager.execute("presentation.toggleMultiline"));
    QVERIFY(manager.execute("presentation.toggleAllRows", {{"visible", false}}));
    QVERIFY(manager.execute("presentation.toggleWheelExpandRows"));
    QVERIFY(wheel().enabled); QCOMPARE(wheel().checked, std::optional<bool>(true));
    QVERIFY(manager.execute("presentation.toggleMultiline"));
    QVERIFY(wheel().visible && !wheel().enabled); QCOMPARE(wheel().checked, std::optional<bool>(true));
}

// A bar toggle shows its own window's state; pinning rows follow where the
// tab is, and promoting is offered to floating windows only.
void MenuDescriptionsTest::rowsFollowChecksPinsAndTheirOwnWindow()
{
    WindowManager manager;
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    const auto tab = manager.addTab(first, TabOptions{"One", "label", {}});
    manager.addTab(second, TabOptions{"Two", "label", {}});
    const auto toggle = stateOf(manager, "window.tabBars.toggle", first);
    QVERIFY(toggle.checkable); QCOMPARE(toggle.checked, std::optional<bool>(true));
    QVERIFY(manager.execute("window.tabBars.toggle", {}, first));
    QVERIFY(!manager.tabBarsVisible(first)); QCOMPARE(stateOf(manager, "window.tabBars.toggle", first).checked, std::optional<bool>(false));
    QVERIFY(manager.tabBarsVisible(second)); QCOMPARE(stateOf(manager, "window.tabBars.toggle", second).checked, std::optional<bool>(true));
    QVERIFY(!stateOf(manager, "window.promote", first).visible);
    QVERIFY(!stateOf(manager, "window.focusOwner", first).visible);
    QVERIFY(!stateOf(manager, "workspace.pinTab", first).visible);
    QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
    QVERIFY(stateOf(manager, "workspace.pinTab", first).visible); QVERIFY(!stateOf(manager, "workspace.unpinTab", first).visible);
    QVERIFY(stateOf(manager, "workspace.pinEdge", first).visible); QVERIFY(!stateOf(manager, "workspace.unpinEdge", first).visible);
    QVERIFY(manager.pinTab(tab, true));
    QVERIFY(!stateOf(manager, "workspace.pinTab", first).visible); QVERIFY(stateOf(manager, "workspace.unpinTab", first).visible);
}

// The tab menu closes ranges and moves the tab, the pane menu moves the
// pane; neither offers the other's operations. Content-specific actions go
// first on panes and after core actions on tabs. Every declared context
// command shows exactly once.
void MenuDescriptionsTest::tabAndPaneMenusKeepTheirScopeAndGroups()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, TabOptions{"One", "label", {}});
    const auto pane = manager.model().tab(tab)->activePane; const auto captured = manager.context(window);
    QVERIFY(manager.commands().add({.id = "content.tabIcon", .title = "Icon…", .category = "content",
        .execute = [](const CommandContext&) { return true; },
        .contextMenus = {{ContextMenuTarget::Tab, {}, "label", 5}}}));
    QVERIFY(manager.commands().add({.id = "content.copy", .title = "Copy", .category = "content",
        .execute = [](const CommandContext&) { return true; },
        .contextMenus = {{ContextMenuTarget::Pane, {}, "label", 5}}}));

    const auto tabMenu = describeContextMenu(CommandMenuSurface::Tab, &manager, captured);
    const auto paneMenu = describeContextMenu(CommandMenuSurface::Pane, &manager, captured);
    QCOMPARE(tabMenu.first().commandId, QStringLiteral("workspace.closeTab"));
    QCOMPARE(tabMenu.last().commandId, QStringLiteral("content.tabIcon"));
    QCOMPARE(paneMenu.first().commandId, QStringLiteral("content.copy"));
    const auto* closeRange = itemWithId(tabMenu, "tab.closeRange"); QVERIFY(closeRange);
    QCOMPARE(ids(closeRange->children), (QStringList{"workspace.closeTabs.others", "workspace.closeTabs.left", "workspace.closeTabs.right", "workspace.closeTabs.all"}));
    QVERIFY(itemWithId(tabMenu, "tab.move")); QVERIFY(itemWithId(paneMenu, "pane.move"));
    QHash<QString, int> tabCommands, paneCommands;
    walk(tabMenu, tabCommands); walk(paneMenu, paneCommands);
    QCOMPARE(tabCommands.value("pane.extractFloating"), 0); QCOMPARE(paneCommands.value("workspace.closeTab"), 0);
    for (const auto* occurrences : {&tabCommands, &paneCommands}) for (auto count : *occurrences) QCOMPARE(count, 1);
    verifySeparators(tabMenu); verifySeparators(paneMenu);
    QCOMPARE(describeCommandAction(&manager, "tab.topBar.setSharing", captured)->checked, std::optional<bool>(true));
    QVERIFY(manager.commands().execute("tab.topBar.setSharing", captured));
    QCOMPARE(describeCommandAction(&manager, "tab.topBar.setSharing", captured)->checked, std::optional<bool>(false));
    QCOMPARE(manager.model().tab(tab)->activePane, pane);
    for (const auto surface : {CommandMenuSurface::Tab, CommandMenuSurface::Group, CommandMenuSurface::Pane, CommandMenuSurface::Window}) {
        const auto current = describeContextMenu(surface, &manager, captured);
        QHash<QString, int> occurrences;
        walk(current, occurrences);
        const auto declarations = declaredMenuCommands(surface);
        QCOMPARE(QSet<QString>(declarations.cbegin(), declarations.cend()).size(), declarations.size());
        for (const auto& id : declarations) {
            QVERIFY2(manager.commands().find(id), qPrintable(id));
            QCOMPARE(occurrences.value(id), 1);
        }
        verifySeparators(current);
    }
}

// A floating window's menus derive from the same main menu definition,
// include host menus and contributions, and filter out workbench-only items.
void MenuDescriptionsTest::floatingMenusAreLocalAndFilterWorkbenchActions()
{
    WindowManager manager;
    const auto owner = manager.createWindow();
    manager.addTab(owner, TabOptions{"owner", {}, {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, TabOptions{"floating", {}, {}});
    contributeApplicationCommands(manager);
    QVERIFY(manager.commands().add({"host.localLate", "本地工具", "tools", {}, {}, [](const CommandContext&) { return true; }, {"view", "检查"}, 20}));
    const auto tree = describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, floating);
    QCOMPARE(ids(menuAt(tree, {"file"})->children),
        (QStringList{"host.newTab", "window.settings", "preferences.openKeyboardShortcuts", "workspace.closeTab", "window.close"}));
    QCOMPARE(ids(menuAt(tree, {"view", "检查"})->children), QStringList{"host.localLate"});
    QCOMPARE(ids(menuAt(tree, {"terminal"})->children), QStringList{"terminal.reconnect"});
    QCOMPARE(ids(menuAt(tree, {"server"})->children), QStringList{"server.connect"});
    QHash<QString, int> occurrences; walk(tree, occurrences);
    for (const auto* id : {"application.exit", "layout.save", "layout.reset", "window.new", "window.statusBar.toggle", "window.demote"}) {
        QVERIFY2(excludedInFloatingMenu(QString::fromLatin1(id)), id);
        QCOMPARE(occurrences.value(QString::fromLatin1(id)), 0);
    }
    for (auto count : occurrences) QCOMPARE(count, 1);
    verifySeparators(tree);
    QHash<QString, int> again; walk(describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, floating), again);
    QCOMPARE(again, occurrences);
}

// The window list ends the Window menu after one separator: each
// workbench, then its floating windows indented under it, following
// changes of family and closed windows.
void MenuDescriptionsTest::windowListGroupsFamiliesAtTheEnd()
{
    WindowManager manager;
    WindowOptions firstOptions; firstOptions.title = "First family";
    WindowOptions secondOptions; secondOptions.title = "Second family";
    const auto first = manager.createWindow(WindowKind::Workbench, firstOptions);
    const auto second = manager.createWindow(WindowKind::Workbench, secondOptions);
    manager.addTab(first, TabOptions{"First", {}, {}});
    manager.addTab(second, TabOptions{"Second", {}, {}});
    const auto firstChild = manager.createWindow(WindowKind::Floating, {}, first);
    const auto secondChild = manager.createWindow(WindowKind::Floating, {}, second);
    const auto anotherFirstChild = manager.createWindow(WindowKind::Floating, {}, first);
    manager.addTab(firstChild, TabOptions{"Child one", {}, {}});
    manager.addTab(secondChild, TabOptions{"Child two", {}, {}});
    manager.addTab(anotherFirstChild, TabOptions{"Child three", {}, {}});
    const auto listed = [&] {
        const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, first);
        const auto items = menuAt(tree, {"window"})->children;
        QVector<WindowId> result;
        int separators = 0;
        for (qsizetype index = 0; index < items.size(); ++index) {
            const auto& item = items.at(index);
            if (item.id == QStringLiteral("WindowListSeparator")) ++separators;
            if (item.kind != MenuItemDescription::Kind::Window) {
                if (!result.isEmpty()) return QVector<WindowId>{}; // the list must end the menu
                continue;
            }
            if (result.isEmpty() && items.at(index - 1).id != QStringLiteral("WindowListSeparator")) return QVector<WindowId>{};
            const auto id = item.arguments.value("targetWindow").toUuid();
            if (!item.action.checkable || item.depth != (manager.model().window(id)->kind == WindowKind::Floating ? 1 : 0)
                || !item.action.title.contains(manager.windowCaption(id))) return QVector<WindowId>{};
            result.append(id);
        }
        return separators == 1 ? result : QVector<WindowId>{};
    };
    QCOMPARE(listed(), (QVector<WindowId>{first, firstChild, anotherFirstChild, second, secondChild}));
    QVERIFY(manager.reassignFamily(firstChild, second));
    QVERIFY(manager.requestCloseWindow(anotherFirstChild));
    QCOMPARE(listed(), (QVector<WindowId>{first, second, firstChild, secondChild}));
}

void MenuDescriptionsTest::tabAppearanceTogglesAreCheckedAndOutsideMainMenu_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<QString>("id");
    QTest::newRow("floating") << true << QStringLiteral("presentation.toggleIcons");
    for (const auto* id : {"presentation.toggleIcons", "presentation.toggleNewTabButton", "presentation.toggleNumbers",
                           "presentation.toggleSidebarTitleClipping", "presentation.toggleMultiline", "presentation.toggleAllRows",
                           "presentation.toggleWheelExpandRows"})
        QTest::newRow(id) << false << QString::fromLatin1(id);
}

// Tab appearance toggles stay out of the main menu (they live in Settings,
// the tab bar context menu, and the command palette) and still report
// checkable state and emit one notice when executed.
void MenuDescriptionsTest::tabAppearanceTogglesAreCheckedAndOutsideMainMenu()
{
    QFETCH(bool, floating); QFETCH(QString, id);
    WindowManager manager;
    if (id == "presentation.toggleAllRows" || id == "presentation.toggleWheelExpandRows") {
        auto appearance = manager.tabAppearance();
        appearance.multiline = true;
        if (id == "presentation.toggleWheelExpandRows") {
            appearance.showAllRows = false;
            appearance.rowExpansion = TabRowExpansion::Push;
        }
        QVERIFY(manager.setTabAppearance(appearance));
    }
    const auto owner = manager.createWindow();
    const auto window = floating ? manager.createWindow(WindowKind::Floating, {}, owner) : owner;
    const auto tab = manager.addTab(window, TabOptions{"Retained", "label", {}});
    const auto tree = describeApplicationMenu(floating ? CommandMenuSurface::FloatingApplication : CommandMenuSurface::Application, &manager, window);
    QHash<QString, int> occurrences; walk(tree, occurrences);
    QCOMPARE(occurrences.value(id), 0);
    const auto value = [&id](const TabAppearance& appearance) {
        if (id == "presentation.toggleIcons") return appearance.showIcons;
        if (id == "presentation.toggleNewTabButton") return appearance.showNewTabButton;
        if (id == "presentation.toggleNumbers") return appearance.showNumbers;
        if (id == "presentation.toggleSidebarTitleClipping") return appearance.clipSidebarTitles;
        if (id == "presentation.toggleMultiline") return appearance.multiline;
        if (id == "presentation.toggleAllRows") return appearance.showAllRows;
        return appearance.wheelExpandRows;
    };
    const bool initial = value(manager.tabAppearance());
    const auto state = stateOf(manager, id, window);
    QVERIFY(state.checkable && state.enabled); QCOMPARE(state.checked, std::optional<bool>(initial));
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    for (const bool expectedValue : {!initial, initial}) {
        changes.clear();
        QVERIFY(manager.executeInContext(id, manager.context(window)));
        QCOMPARE(value(manager.tabAppearance()), expectedValue);
        QCoreApplication::processEvents(); QCOMPARE(changes.count(), 1);
        QCOMPARE(stateOf(manager, id, window).checked, std::optional<bool>(expectedValue));
    }
    QVERIFY(manager.model().tab(tab)); QVERIFY(manager.model().validate().ok);
}

void MenuDescriptionsTest::tabBarMenusOfferTheirOwnKindOfBar_data()
{
    QTest::addColumn<bool>("pinned");
    QTest::newRow("central") << false; QTest::newRow("pinned") << true;
}

// A tab bar's menu has the icon and number toggles and the placement of its
// own kind of bar, central or pinned sidebar. Row options follow multiline,
// and the wheel needs rows that fold (tab strip design 3.4).
void MenuDescriptionsTest::tabBarMenusOfferTheirOwnKindOfBar()
{
    QFETCH(bool, pinned);
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, TabOptions{"Target", "label", {}});
    if (pinned) QVERIFY(manager.moveTabToEdge(tab, Edge::Left, true));
    const auto group = manager.model().groupForTab(tab);
    auto context = manager.context(window);
    context.group = group; context.tab = tab;
    QVector<MenuItemDescription> menu;
    const auto row = [&](const QString& id) -> const MenuItemDescription* {
        menu = describeTabPresentationMenu(&manager, context);
        const auto* item = itemWithId(menu, id);
        return item && item->action.visible ? item : nullptr;
    };
    const auto choose = [&](const QString& id) {
        const auto* item = row(id);
        if (!item || !item->action.enabled) return false;
        auto chosen = context; chosen.args = item->arguments;
        return manager.executeInContext(item->commandId, chosen);
    };
    const QString icons = pinned ? "presentation.toggleSidebarIcons" : "presentation.toggleIcons";
    const QString numbers = pinned ? "presentation.toggleSidebarNumbers" : "presentation.toggleNumbers";
    QVERIFY(row(icons) && row(numbers));
    QCOMPARE(row(icons)->action.checked, std::optional<bool>(!pinned));
    QCOMPARE(row(numbers)->action.checked, std::optional<bool>(false));
    QVERIFY(!row(pinned ? "presentation.toggleIcons" : "presentation.toggleSidebarIcons"));
    QVERIFY(!row(pinned ? "presentation.toggleNumbers" : "presentation.toggleSidebarNumbers"));
    QVERIFY(row("presentation.toggleMultiline"));
    QCOMPARE(row("presentation.toggleMultiline")->action.checked, std::optional<bool>(false));
    QVERIFY(!row("presentation.toggleWheelExpandRows"));
    QVERIFY(choose("presentation.toggleMultiline"));
    QVERIFY(manager.tabAppearance().multiline);
    QVERIFY(row("presentation.toggleWheelExpandRows") && !row("presentation.toggleWheelExpandRows")->action.enabled);
    QVERIFY(choose("presentation.setRowExpansion.push"));
    QCOMPARE(manager.tabAppearance().rowExpansion, TabRowExpansion::Push);
    QCOMPARE(row("presentation.toggleAllRows")->action.checked, std::optional<bool>(true));
    QVERIFY(choose("presentation.toggleAllRows"));
    QVERIFY(!manager.tabAppearance().showAllRows);
    QVERIFY(choose("presentation.toggleWheelExpandRows"));
    QVERIFY(manager.tabAppearance().wheelExpandRows);
    const QString placement = pinned ? "presentation.setPinnedPlacement" : "presentation.setCentralPlacement";
    QVERIFY(!row(pinned ? "presentation.setCentralPlacement.top" : "presentation.setPinnedPlacement.top"));
    QCOMPARE(row(placement + ".top")->action.checked, std::optional<bool>(true));
    QCOMPARE(row(placement + ".bottom")->action.checked, std::optional<bool>(false));
    QVERIFY(choose(placement + ".bottom"));
    QCOMPARE(pinned ? manager.tabAppearance().pinnedPlacement : manager.tabAppearance().centralPlacement, TabBarPlacement::Bottom);
    QCOMPARE(pinned ? manager.tabAppearance().centralPlacement : manager.tabAppearance().pinnedPlacement, TabBarPlacement::Top);
    QCOMPARE(manager.model().groupForTab(tab), group); QVERIFY(manager.model().validate().ok);
}

void MenuDescriptionsTest::tabFolderMenuOffersIconChoicesAndUpdatesSelection()
{
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto first = manager.addTab(window, TabOptions{"First", "label", {}});
    const auto second = manager.addTab(window, TabOptions{"Second", "label", {}});
    const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Work"), QStringLiteral("blue"));
    QVERIFY(!folder.isNull());
    QVERIFY(manager.activateTab(first));

    const auto captured = manager.context(window);
    const auto menu = describeContextMenu(CommandMenuSurface::TabFolder, &manager, captured);
    QHash<QString, int> occurrences;
    walk(menu, occurrences);
    const auto declarations = declaredMenuCommands(CommandMenuSurface::TabFolder);
    QCOMPARE(QSet<QString>(declarations.cbegin(), declarations.cend()).size(), declarations.size());
    for (const auto& id : declarations) {
        QVERIFY2(manager.commands().find(id), qPrintable(id));
        QCOMPARE(occurrences.value(id), 1);
    }
    verifySeparators(menu);

    const auto* iconMenu = itemWithId(menu, QStringLiteral("tabFolder.setIcon"));
    QVERIFY(iconMenu);
    QCOMPARE(iconMenu->kind, MenuItemDescription::Kind::Submenu);
    QCOMPARE(iconMenu->menuId, QStringLiteral("FolderIconChoices"));
    const auto icons = tabFolderIcons();
    QCOMPARE(iconMenu->children.size(), icons.size());
    for (int index = 0; index < icons.size(); ++index) {
        const auto& choice = iconMenu->children.at(index);
        QCOMPARE(choice.commandId, QStringLiteral("tabFolder.setIcon"));
        QCOMPARE(choice.arguments.value(QStringLiteral("icon")).toString(), icons.at(index).first);
        QCOMPARE(choice.iconName, icons.at(index).first);
        QCOMPARE(choice.action.title, icons.at(index).second);
        QVERIFY(choice.action.checkable);
        QCOMPARE(choice.action.checked, std::optional<bool>(icons.at(index).first.isEmpty()));
    }

    const auto* star = itemWithId(iconMenu->children, QStringLiteral("star"));
    QVERIFY(star);
    auto chosen = captured;
    chosen.args = star->arguments;
    QVERIFY(manager.executeInContext(star->commandId, chosen));
    QCOMPARE(manager.model().folder(folder)->icon, QStringLiteral("star"));

    const auto refreshed = describeContextMenu(CommandMenuSurface::TabFolder, &manager, captured);
    const auto* refreshedIcons = itemWithId(refreshed, QStringLiteral("tabFolder.setIcon"));
    QVERIFY(refreshedIcons);
    QCOMPARE(itemWithId(refreshedIcons->children, QStringLiteral("default"))->action.checked, std::optional<bool>(false));
    QCOMPARE(itemWithId(refreshedIcons->children, QStringLiteral("star"))->action.checked, std::optional<bool>(true));
}

void MenuDescriptionsTest::tabListMenuUsesContentSymbols()
{
    WindowManager manager;
    manager.setContentSymbol(QStringLiteral("terminal"), QStringLiteral("terminal"));
    const auto window = manager.createWindow();
    const auto registered = manager.addTab(window, TabOptions{QStringLiteral("Shell"), QStringLiteral("terminal"), {}});
    const auto group = manager.model().groupForTab(registered);
    manager.addTab(window, TabOptions{QStringLiteral("Notes"), QStringLiteral("unregistered"), {}}, group);

    const auto list = describeTabListMenu(&manager, group);
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).iconName, QStringLiteral("terminal"));
    QCOMPARE(list.at(1).iconName, QStringLiteral("window"));

    auto appearance = manager.tabAppearance();
    appearance.showIcons = false;
    QVERIFY(manager.setTabAppearance(appearance));
    for (const auto& row : describeTabListMenu(&manager, group))
        QVERIFY(row.iconName.isEmpty());
}

void MenuDescriptionsTest::paneSymbolOverridesContentSymbolAndIsNotSaved()
{
    WindowManager manager;
    manager.setContentSymbol(QStringLiteral("terminal"), QStringLiteral("terminal"));
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, TabOptions{QStringLiteral("Shell"), QStringLiteral("terminal"), {}});
    const auto group = manager.model().groupForTab(tab);
    const auto firstPane = manager.model().tab(tab)->activePane;

    QSignalSpy changed(&manager, &WindowManager::tabSymbolChanged);
    QVERIFY(manager.setPaneSymbol(firstPane, QStringLiteral("os/ubuntu")));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().first().toUuid(), tab);
    QCOMPARE(manager.tabSymbol(tab), QStringLiteral("os/ubuntu"));
    QCOMPARE(describeTabListMenu(&manager, group).first().iconName, QStringLiteral("os/ubuntu"));
    // Setting the same symbol again emits no duplicate notification.
    QVERIFY(manager.setPaneSymbol(firstPane, QStringLiteral("os/ubuntu")));
    QCOMPARE(changed.count(), 1);

    // Splitting and switching panes follows the active pane's symbol.
    const auto secondPane = manager.splitPane(tab, firstPane, Placement::Right);
    QVERIFY(manager.setPaneSymbol(secondPane, QStringLiteral("os/debian")));
    QVERIFY(manager.focusPane(tab, secondPane));
    QCOMPARE(manager.tabSymbol(tab), QStringLiteral("os/debian"));
    QVERIFY(manager.focusPane(tab, firstPane));
    QCOMPARE(manager.tabSymbol(tab), QStringLiteral("os/ubuntu"));

    // Not saved in the layout: restored tabs fall back until content reports again.
    const QJsonObject saved = manager.saveLayout();
    WindowManager restored;
    restored.setContentSymbol(QStringLiteral("terminal"), QStringLiteral("terminal"));
    QVERIFY(restored.restoreLayout(saved).ok);
    QCOMPARE(restored.tabSymbol(tab), QStringLiteral("terminal"));

    // Clearing the pane symbol returns to the content type's symbol.
    QVERIFY(manager.setPaneSymbol(firstPane, {}));
    QCOMPARE(manager.tabSymbol(tab), QStringLiteral("terminal"));
    QCOMPARE(describeTabListMenu(&manager, group).first().iconName, QStringLiteral("terminal"));
}

void MenuDescriptionsTest::tabCreationMenuCarriesAndUpdatesCommandIcons()
{
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, TabOptions{QStringLiteral("One"), QStringLiteral("label"), {}});
    const auto group = manager.model().groupForTab(tab);
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(manager.commands().add({.id = QStringLiteral("test.a"), .title = QStringLiteral("Ubuntu"), .execute = run, .icon = QStringLiteral("os/ubuntu")}));
    QVERIFY(manager.commands().add({.id = QStringLiteral("test.b"), .title = QStringLiteral("Debian"), .execute = run, .icon = QStringLiteral("os/debian")}));
    QVERIFY(manager.setTabCreationCommands(QStringLiteral("test.a"), {QStringLiteral("test.a"), QStringLiteral("test.b")}));

    auto menu = describeTabCreationMenu(&manager, window, group);
    QCOMPARE(menu.size(), 2);
    QCOMPARE(menu.at(0).iconName, QStringLiteral("os/ubuntu"));
    QCOMPARE(menu.at(1).iconName, QStringLiteral("os/debian"));

    QSignalSpy changed(&manager, &WindowManager::commandsChanged);
    QVERIFY(manager.commands().setIcon(QStringLiteral("test.a"), QStringLiteral("rocket")));
    QTRY_COMPARE(changed.count(), 1);
    menu = describeTabCreationMenu(&manager, window, group);
    QCOMPARE(menu.at(0).iconName, QStringLiteral("rocket"));
}

void MenuDescriptionsTest::fileMenuBeginsWithNewTabsAndEndsWithExit()
{
    WindowManager manager;
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(manager.commands().add({"layout.save", "Save", "file", {}, {}, run, {"file"}, 40}));
    QVERIFY(manager.commands().add({"application.exit", "Exit", "file", {}, {}, run, {"file"}, 100}));
    QVERIFY(manager.commands().add({"host.term", "New terminal", "file", {}, {}, run, {"file", "newTab"}, 1}));
    const auto window = manager.createWindow();
    manager.addTab(window, TabOptions{"One", "label", {}});

    const auto visibleEntries = [](const QVector<MenuItemDescription>& items) {
        QStringList result;
        for (const auto& item : items)
            if (item.action.visible)
                result.append(item.kind == MenuItemDescription::Kind::Separator ? QStringLiteral("---") : item.id);
        return result;
    };

    auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    verifySeparators(tree);
    QCOMPARE(visibleEntries(menuAt(tree, {"file"})->children),
        (QStringList{"file.newTab", "window.new", "---", "layout.save", "---",
            "window.settings", "preferences.openKeyboardShortcuts", "---",
            "workspace.closeTab", "window.close", "---", "application.exit"}));

    // Adding an unpathed file command keeps the File menu unchanged.
    QVERIFY(manager.commands().add({"script.fileTool", "Script file tool", "file", {}, {}, run}));
    tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    verifySeparators(tree);
    QCOMPARE(visibleEntries(menuAt(tree, {"file"})->children),
        (QStringList{"file.newTab", "window.new", "---", "layout.save", "---",
            "window.settings", "preferences.openKeyboardShortcuts", "---",
            "workspace.closeTab", "window.close", "---", "application.exit"}));
}

// Prevents window.demote, window.reassignFamily, and window.focusOwner from
// advertising themselves as enabled/visible when no eligible target exists.
void MenuDescriptionsTest::windowFamilyCommandsRequireEligibleTargets()
{
    WindowManager manager;
    const auto first = manager.createWindow(WindowKind::Workbench, {QStringLiteral("First")});
    manager.addTab(first, TabOptions{QStringLiteral("One"), QStringLiteral("label"), {}});
    const auto ownedFloating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Owned")}, first);
    manager.addTab(ownedFloating, TabOptions{QStringLiteral("Two"), QStringLiteral("label"), {}});
    WindowOptions standaloneOpts{QStringLiteral("Standalone")};
    standaloneOpts.independent = true;
    const auto standaloneFloating = manager.createWindow(WindowKind::Floating, standaloneOpts);
    manager.addTab(standaloneFloating, TabOptions{QStringLiteral("Three"), QStringLiteral("label"), {}});

    // With only one workbench: demote has no other workbench; owned floating has no
    // other family to move to; standalone floating has no owner to focus or reassign.
    QVERIFY(!stateOf(manager, QStringLiteral("window.demote"), first).enabled);
    QVERIFY(!stateOf(manager, QStringLiteral("window.reassignFamily"), ownedFloating).enabled);
    QVERIFY(!stateOf(manager, QStringLiteral("window.reassignFamily"), standaloneFloating).enabled);
    QVERIFY(stateOf(manager, QStringLiteral("window.focusOwner"), ownedFloating).visible);
    QVERIFY(stateOf(manager, QStringLiteral("window.focusOwner"), ownedFloating).enabled);
    QVERIFY(!stateOf(manager, QStringLiteral("window.focusOwner"), standaloneFloating).visible);
    QVERIFY(!stateOf(manager, QStringLiteral("window.focusOwner"), standaloneFloating).enabled);

    const auto standaloneMenu = describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, standaloneFloating);
    const auto* focusOwnerItem = itemWithId(menuAt(standaloneMenu, {QStringLiteral("window")})->children, QStringLiteral("window.focusOwner"));
    const auto* standaloneReassign = itemWithId(menuAt(standaloneMenu, {QStringLiteral("window")})->children, QStringLiteral("window.reassignFamily"));
    QVERIFY(!focusOwnerItem || !focusOwnerItem->action.visible);
    QVERIFY(!standaloneReassign || !standaloneReassign->action.visible);

    const auto singleWbMenu = describeApplicationMenu(CommandMenuSurface::Application, &manager, first);
    const auto* demoteSingle = itemWithId(menuAt(singleWbMenu, {QStringLiteral("window")})->children, QStringLiteral("window.demote"));
    QVERIFY(!demoteSingle || !demoteSingle->action.visible);

    const auto ownedSingleMenu = describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, ownedFloating);
    const auto* reassignSingle = itemWithId(menuAt(ownedSingleMenu, {QStringLiteral("window")})->children, QStringLiteral("window.reassignFamily"));
    QVERIFY(!reassignSingle || !reassignSingle->action.visible);

    // Adding a second workbench enables demote and reassignFamily for ownedFloating
    // (still disabled for standaloneFloating), and shows them in the Window menu.
    const auto second = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Second")});
    manager.addTab(second, TabOptions{QStringLiteral("Four"), QStringLiteral("label"), {}});
    QVERIFY(stateOf(manager, QStringLiteral("window.demote"), first).enabled);
    QVERIFY(stateOf(manager, QStringLiteral("window.reassignFamily"), ownedFloating).enabled);
    QVERIFY(!stateOf(manager, QStringLiteral("window.reassignFamily"), standaloneFloating).enabled);

    const auto ownedMenu = describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, ownedFloating);
    const auto* reassignItem = itemWithId(menuAt(ownedMenu, {QStringLiteral("window")})->children, QStringLiteral("window.reassignFamily"));
    QVERIFY(reassignItem && reassignItem->action.visible && reassignItem->action.enabled);
    QVERIFY(manager.execute(QStringLiteral("window.reassignFamily"), {{QStringLiteral("targetWindow"), second}}, ownedFloating));
    QCOMPARE(manager.model().familyRoot(manager.model().window(ownedFloating)->familyId), second);
}

WINDOW_SYSTEM_TEST_MAIN(MenuDescriptionsTest, "menu-descriptions", Gui)
#include "menu_descriptions_test.moc"
