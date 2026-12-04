// SPDX-License-Identifier: MIT
// The command menus as their descriptions give them: the application tree,
// its groups and directional families, contributions by path, order and
// category, the state each row shows, the tab, pane and group menus, the
// floating window's local menus, the window list and the tab appearance
// toggles. The Quick menus show these descriptions; on a Quick workbench:
// menus on a clicked tab or pane, a late root menu in the menu strip's
// customization, menus going with their window and its kind, and a chosen
// command dropped with its workspace.
#include "translation_checks.hpp"
#include "commands/menu_definition.hpp"
#include "commands/menu_description.hpp"
#include "quick/button_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/status_bar_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "native_input.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QContextMenuEvent>
#include <QCursor>
#include <QHash>
#include <QPointer>
#include <QScreen>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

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
    for (const auto& command : QVector<Command>{
        {"application.exit", "退出", "file", {}, {}, [](const CommandContext&) { return true; }, {"file"}, 100},
        {"help.about", "关于宿主", "help", {}, {}, [](const CommandContext&) { return true; }, {"help"}, 10},
        {"layout.reset", "恢复初始工作区布局", "view", {}, {}, [](const CommandContext&) { return true; }, {"layout"}, 1000},
        {"layout.save", "保存工作区布局", "file", QKeySequence("Ctrl+S"), {}, [](const CommandContext&) { return true; }, {"file"}, 40},
        {"host.newTab", "新建工作区标签", "file", {}, {}, [](const CommandContext&) { return true; }, {"file"}, 10}})
        QVERIFY(manager.commands().add(command));
}
CommandActionDescription stateOf(WindowManager& manager, const QString& id, WindowId window)
{
    return describeCommandAction(&manager, id, manager.context(window)).value_or(CommandActionDescription{});
}

// A Quick workbench whose content items stay with their panes.
struct QuickFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    QuickFixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    ~QuickFixture() { workspace.reset(); }
    QQuickWindow* show(WindowId window) const
    {
        QQuickWindow* view = nullptr;
        if (!QTest::qWaitFor([&] { return (view = workspace->window(window)); })) return nullptr;
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) ? view : nullptr;
    }
};

// Moves the keyboard to the open menu's row named `id`, from its first row.
bool highlight(QQuickWindow* menu, const QString& id)
{
    QQuickItem* row = nullptr;
    if (!QTest::qWaitForWindowExposed(menu)
        || !QTest::qWaitFor([&] { return (row = namedItem(menu->contentItem(), id)); })) return false;
    QTest::keyClick(menu, Qt::Key_Home);
    for (int step = 0; step < 40 && !row->property("highlighted").toBool(); ++step) QTest::keyClick(menu, Qt::Key_Down);
    return row->property("highlighted").toBool();
}

// Opens a root of the window's menu bar with the mouse.
QQuickWindow* openRoot(QQuickWindow* view, const QString& root)
{
    auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip"));
    auto* button = bar ? namedItem(bar, root) : nullptr;
    if (!button) return nullptr;
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    if (!QTest::qWaitFor([&] { return popup(view); })) return nullptr;
    auto* menu = popup(view);
    return QTest::qWaitForWindowExposed(menu) ? menu : nullptr;
}

quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}
} // namespace

class MenuStructureTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); qApp->setQuitOnLastWindowClosed(false); }
    void init()
    {
        // An open menu follows the root under the real cursor; keep it off the windows.
        QCursor::setPos(QGuiApplication::primaryScreen()->availableGeometry().bottomRight() - QPoint(16, 16));
    }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void applicationTreeUsesSemanticGroupsAndCoversEveryCommand();
    void directionalFamiliesHaveAConsistentOrder();
    void layoutMenusIdentifyTheSourceObjectAndConversionTarget();
    void groupContextMenusDoNotPretendToOperateOnASingleTab();
    void contributionsFollowTheirPathOrderAndCategory();
    void rowsFollowChecksPinsAndTheirOwnWindow();
    void tabAndPaneMenusKeepTheirScopeAndGroups();
    void floatingMenusAreLocalAndStayClassified();
    void windowListGroupsFamiliesAtTheEnd();
    void tabAppearanceTogglesAreClassifiedAndChecked_data();
    void tabAppearanceTogglesAreClassifiedAndChecked();
    void wheelRowsRequireMultilineAndResetWithIt_data();
    void wheelRowsRequireMultilineAndResetWithIt();
    void cascadingMenusKeepTheParentMenu();
    void tabBarMenusOfferTheirOwnKindOfBar_data();
    void tabBarMenusOfferTheirOwnKindOfBar();
    void contextMenusMoveTheClickedTabOrPane_data();
    void contextMenusMoveTheClickedTabOrPane();
    void floatingChromeHasOnlyItsLocalStrips();
    void lateRootMenusJoinTheMenuStripCustomization();
    void menusGoWithTheirWindowAndItsKind();
    void aChosenCommandIsDroppedWithItsWorkspace_data();
    void aChosenCommandIsDroppedWithItsWorkspace();
};

void MenuStructureTest::applicationTreeUsesSemanticGroupsAndCoversEveryCommand()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto builtins = manager.commands().commands();
    contributeApplicationCommands(manager);
    const auto window = manager.createWindow(); manager.addTab(window, TabOptions{"One", "label", {}});
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    QStringList roots;
    for (const auto& item : tree) if (item.action.visible) roots.append(item.id);
    QCOMPARE(roots, (QStringList{"file", "view", "layout", "window", "tools", "help"}));
    QCOMPARE(ids(menuAt(tree, {"file"})->children), (QStringList{"host.newTab", "window.new", "layout.save", "workspace.closeTab", "window.close", "application.exit"}));
    QCOMPARE(ids(menuAt(tree, {"tools"})->children), (QStringList{"window.settings", "preferences.openKeyboardShortcuts"}));
    QCOMPARE(manager.commands().find("window.settings")->title, QStringLiteral("设置"));
    const auto& layoutActions = menuAt(tree, {"layout"})->children;
    QCOMPARE(layoutActions.last().commandId, QStringLiteral("layout.reset"));
    QHash<QString, int> occurrences;
    walk(tree, occurrences); verifySeparators(tree);
    const auto declarations = declaredMenuCommands(CommandMenuSurface::Application);
    QCOMPARE(QSet<QString>(declarations.cbegin(), declarations.cend()).size(), declarations.size());
    for (const auto& definition : builtins) {
        const auto reason = applicationMenuExclusion(definition.id);
        QVERIFY2(declarations.contains(definition.id) || !reason.isEmpty(), qPrintable("Unclassified module command: " + definition.id));
        QCOMPARE(occurrences.value(definition.id), reason.isEmpty() ? 1 : 0);
    }
    for (auto count : occurrences) QCOMPARE(count, 1);
    for (const auto& definition : manager.commands().commands())
        if (applicationMenuExclusion(definition.id).isEmpty()) QCOMPARE(occurrences.value(definition.id), 1);
}

void MenuStructureTest::directionalFamiliesHaveAConsistentOrder()
{
    WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
    manager.addTab(window, TabOptions{"One", "label", {}});
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const QList<QPair<QStringList, QString>> families{
        {{"view", "focusGroup"}, "workspace.focusGroup."}, {{"view", "focusPane"}, "pane.focus."},
        {{"layout", "currentGroup", "createGroup"}, "workspace.splitGroup."},
        {{"layout", "currentGroup", "resizeGroup"}, "workspace.resizeGroup."},
        {{"layout", "currentGroup", "moveGroup", "placeBesideGroup"}, "group.move."},
        {{"layout", "currentPane", "splitPane"}, "pane.split."},
        {{"layout", "currentPane", "swapPane"}, "pane.swap."},
        {{"layout", "currentTab", "moveTab", "moveToAdjacentGroup"}, "workspace.moveTabToGroup."},
        {{"layout", "currentPane", "movePane", "mergeIntoAdjacentGroup"}, "pane.moveToGroup."}};
    for (const auto& [path, prefix] : families) {
        const auto* menu = menuAt(tree, path); QVERIFY2(menu, qPrintable(path.join('/')));
        QCOMPARE(ids(menu->children, false), (QStringList{prefix + "left", prefix + "right", prefix + "up", prefix + "down"}));
    }
    QCOMPARE(ids(menuAt(tree, {"window", "switchWindow", "allWindows"})->children),
        (QStringList{"window.focusPrevious.all", "window.focusNext.all"}));
}

void MenuStructureTest::layoutMenusIdentifyTheSourceObjectAndConversionTarget()
{
    WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
    manager.addTab(window, TabOptions{"One", "label", {}});
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto* layout = menuAt(tree, {"layout"}); QVERIFY(layout);
    QStringList objectNames, objectTitles;
    for (const auto& child : layout->children) if (child.kind == MenuItemDescription::Kind::Submenu) {
        objectNames.append(child.id); objectTitles.append(child.action.title);
    }
    QCOMPARE(objectNames, (QStringList{"layout.groups", "layout.tab", "layout.folder", "layout.panes"}));
    QCOMPARE(objectTitles, (QStringList{"当前标签组", "当前标签", "当前标签夹", "当前窗格"}));
    QCOMPARE(ids(menuAt(tree, {"layout", "currentGroup", "convertGroup"})->children, false),
        (QStringList{"group.convertToTab", "group.moveIntoTab",
            "group.convertToFolder.left", "group.convertToFolder.right",
            "group.convertToFolder.up", "group.convertToFolder.down", "group.convertToFolder"}));
    QCOMPARE(ids(menuAt(tree, {"layout", "currentTab", "convertTab"})->children, false),
        (QStringList{"tab.convertToGroup", "tab.moveIntoTab"}));
    const auto paneMoves = ids(menuAt(tree, {"layout", "currentPane", "movePane"})->children, false);
    QCOMPARE(paneMoves, QStringList{"pane.extractToTab"});
    const auto withinTabBar = ids(menuAt(tree, {"layout", "currentTab", "reorderTab"})->children, false);
    QCOMPARE(withinTabBar, (QStringList{"workspace.reorderTab.previous", "workspace.reorderTab.next"}));
    QCOMPARE(ids(menuAt(tree, {"layout", "currentGroup", "sortGroup"})->children, false),
        (QStringList{"group.sort.alphabeticalAscending", "group.sort.alphabeticalDescending", "group.sort.openedAscending",
            "group.sort.openedDescending", "group.sort.visitedAscending", "group.sort.visitedDescending"}));
    const QList<QPair<QStringList, QStringList>> scoped{
        {{"layout", "currentGroup"}, {"group.convertToTab", "group.moveIntoTab", "group.moveToGroup", "group.swap", "group.merge", "group.close"}},
        {{"layout", "currentTab"}, {"tab.convertToGroup", "tab.moveIntoTab", "workspace.moveTabToWindow", "workspace.pinTab", "tab.peek.setSize"}},
        {{"layout", "currentPane"}, {"pane.extractToTab", "pane.moveToTab", "pane.moveToWindow", "pane.close"}}};
    QHash<QString, int> all;
    for (const auto& [path, commands] : scoped) {
        const auto* source = menuAt(tree, path); QVERIFY(source);
        QHash<QString, int> occurrences; walk(source->children, occurrences);
        for (const auto& command : commands) {
            QVERIFY2(manager.commands().find(command), qPrintable(command));
            QCOMPARE(occurrences.value(command), 1); ++all[command];
        }
        verifySeparators(source->children);
    }
    for (auto count : all) QCOMPARE(count, 1);
    for (const auto* oldRoot : {"layout.moveGroup", "layout.swapGroup", "layout.mergeGroup", "layout.moveTab", "layout.movePane", "layout.edge"})
        QVERIFY(std::none_of(layout->children.cbegin(), layout->children.cend(), [oldRoot](const auto& item) {
            return item.kind == MenuItemDescription::Kind::Submenu && item.id == QString::fromLatin1(oldRoot);
        }));
}

void MenuStructureTest::groupContextMenusDoNotPretendToOperateOnASingleTab()
{
    WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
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

// A path places a contribution and its order sorts it, whatever its
// category or when it registered; without a path, a known category's
// commands go to its extensions and an unknown one gets its own menu,
// sorted by title. Built-in rows stay, and each contribution shows once.
void MenuStructureTest::contributionsFollowTheirPathOrderAndCategory()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto window = manager.createWindow(); manager.addTab(window, TabOptions{"One", "label", {}});
    const auto before = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto run = [](const CommandContext&) { return true; };
    QVERIFY(manager.commands().add({"extension.last", "Late last", "file", {}, {}, run, {"view", "诊断"}, 30}));
    QVERIFY(manager.commands().add({"extension.first", "Late first", "tools", {}, {}, run, {"view", "诊断"}, 10}));
    QVERIFY(manager.commands().add({"z.custom", "Zulu", "远程管理", {}, {}, run}));
    QVERIFY(manager.commands().add({"a.custom", "Alpha", "远程管理", {}, {}, run}));
    QVERIFY(manager.commands().add({"host.other", "Other view action", "view", {}, {}, run}));
    const auto tree = describeApplicationMenu(CommandMenuSurface::Application, &manager, window);
    const auto* diagnostics = menuAt(tree, {"view", "诊断"}); QVERIFY(diagnostics);
    QCOMPARE(ids(diagnostics->children), (QStringList{"extension.first", "extension.last"}));
    QVERIFY(!menuAt(tree, {"file", "extensions"}));
    QCOMPARE(ids(menuAt(tree, {"view", "extensions"})->children), QStringList{"host.other"});
    const auto* custom = menuAt(tree, {"extensions", "远程管理"}); QVERIFY(custom);
    QVERIFY(custom->action.visible);
    QCOMPARE(ids(custom->children), (QStringList{"a.custom", "z.custom"}));
    QCOMPARE(ids(menuAt(tree, {"file"})->children), ids(menuAt(before, {"file"})->children));
    QHash<QString, int> occurrences; walk(tree, occurrences);
    for (auto count : occurrences) QCOMPARE(count, 1);
    verifySeparators(tree);
    QHash<QString, int> again; walk(describeApplicationMenu(CommandMenuSurface::Application, &manager, window), again);
    QCOMPARE(again, occurrences);
}

// A bar toggle shows its own window's state; pinning rows follow where the
// tab is, and promoting is offered to floating windows only.
void MenuStructureTest::rowsFollowChecksPinsAndTheirOwnWindow()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    const auto tab = manager.addTab(first, TabOptions{"One", "label", {}});
    manager.addTab(second, TabOptions{"Two", "label", {}});
    const auto toggle = stateOf(manager, "window.tabBars.toggle", first);
    QVERIFY(toggle.checkable); QCOMPARE(toggle.checked, std::optional<bool>(true));
    QVERIFY(manager.execute("window.tabBars.toggle", {}, first));
    QVERIFY(!manager.tabBarsVisible(first)); QCOMPARE(stateOf(manager, "window.tabBars.toggle", first).checked, std::optional<bool>(false));
    QVERIFY(manager.tabBarsVisible(second)); QCOMPARE(stateOf(manager, "window.tabBars.toggle", second).checked, std::optional<bool>(true));
    QVERIFY(!stateOf(manager, "window.promote", first).visible);
    QVERIFY(!stateOf(manager, "workspace.pinTab", first).visible);
    QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
    QVERIFY(stateOf(manager, "workspace.pinTab", first).visible); QVERIFY(!stateOf(manager, "workspace.unpinTab", first).visible);
    QVERIFY(manager.pinTab(tab, true));
    QVERIFY(!stateOf(manager, "workspace.pinTab", first).visible); QVERIFY(stateOf(manager, "workspace.unpinTab", first).visible);
}

// The tab menu closes ranges and moves the tab, the pane menu moves the
// pane; neither offers the other's operations. The shared bar row shows
// its state. Every declared context command shows exactly once.
void MenuStructureTest::tabAndPaneMenusKeepTheirScopeAndGroups()
{
    WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, TabOptions{"One", "label", {}});
    const auto pane = manager.model().tab(tab)->activePane; const auto captured = manager.context(window);
    const auto tabMenu = describeContextMenu(CommandMenuSurface::Tab, &manager, captured);
    const auto paneMenu = describeContextMenu(CommandMenuSurface::Pane, &manager, captured);
    const auto* closeRange = itemWithId(tabMenu, "tab.closeRange"); QVERIFY(closeRange);
    QCOMPARE(ids(closeRange->children), (QStringList{"workspace.closeTabs.left", "workspace.closeTabs.right", "workspace.closeTabs.others", "workspace.closeTabs.all"}));
    QVERIFY(itemWithId(tabMenu, "tab.move")); QVERIFY(itemWithId(paneMenu, "pane.move"));
    QHash<QString, int> tabCommands, paneCommands;
    walk(tabMenu, tabCommands); walk(paneMenu, paneCommands);
    QCOMPARE(tabCommands.value("pane.extractFloating"), 0); QCOMPARE(paneCommands.value("workspace.closeTab"), 0);
    for (const auto* occurrences : {&tabCommands, &paneCommands}) for (auto count : *occurrences) QCOMPARE(count, 1);
    verifySeparators(tabMenu); verifySeparators(paneMenu);
    const auto* sharing = itemWithId(paneMenu, "tab.topBar.setSharing"); QVERIFY(sharing);
    QCOMPARE(sharing->action.checked, std::optional<bool>(true));
    QVERIFY(manager.commands().execute("tab.topBar.setSharing", captured));
    const auto refreshed = describeContextMenu(CommandMenuSurface::Pane, &manager, captured);
    QCOMPARE(itemWithId(refreshed, "tab.topBar.setSharing")->action.checked, std::optional<bool>(false));
    QCOMPARE(manager.model().tab(tab)->activePane, pane);
    // Classification is checked for every declared context operation, including
    // currently disabled items and the color action which owns a submenu.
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

// A floating window's menus hold its local operations: every command is
// shown once or excluded with a reason, late contributions join them, and
// whole-application operations stay out.
void MenuStructureTest::floatingMenusAreLocalAndStayClassified()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto owner = manager.createWindow();
    manager.addTab(owner, TabOptions{"owner", {}, {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, TabOptions{"floating", {}, {}});
    contributeApplicationCommands(manager);
    QVERIFY(manager.commands().add({"host.localLate", "本地工具", "tools", {}, {}, [](const CommandContext&) { return true; }, {"tools", "检查"}, 20}));
    const auto tree = describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, floating);
    QCOMPARE(ids(menuAt(tree, {"file"})->children), (QStringList{"host.newTab", "workspace.closeTab", "window.close"}));
    QCOMPARE(ids(menuAt(tree, {"tools"})->children), (QStringList{"window.settings", "preferences.openKeyboardShortcuts"}));
    QCOMPARE(ids(menuAt(tree, {"tools", "检查"})->children), QStringList{"host.localLate"});
    QHash<QString, int> occurrences; walk(tree, occurrences);
    for (const auto* id : {"application.exit", "layout.save", "layout.reset", "window.new", "window.statusBar.toggle", "window.demote"}) {
        QVERIFY2(!floatingMenuExclusion(QString::fromLatin1(id)).isEmpty(), id);
        QCOMPARE(occurrences.value(QString::fromLatin1(id)), 0);
    }
    for (const auto& definition : manager.commands().commands())
        QCOMPARE(occurrences.value(definition.id), floatingMenuExclusion(definition.id).isEmpty() ? 1 : 0);
    verifySeparators(tree);
    QHash<QString, int> again; walk(describeApplicationMenu(CommandMenuSurface::FloatingApplication, &manager, floating), again);
    QCOMPARE(again, occurrences);
}

// The window list ends the Window menu after one separator: each
// workbench, then its floating windows indented under it, following
// changes of family and closed windows.
void MenuStructureTest::windowListGroupsFamiliesAtTheEnd()
{
    WindowManager manager(WindowManager::Presentation::External);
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

void MenuStructureTest::tabAppearanceTogglesAreClassifiedAndChecked_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<QString>("id");
    for (const bool floating : {false, true})
        for (const auto* id : {"presentation.toggleIcons", "presentation.toggleNewTabButton", "presentation.toggleNumbers",
                               "presentation.toggleTitleClipping", "presentation.toggleSidebarTitleClipping", "presentation.toggleMultiline", "presentation.toggleWheelExpandRows"})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(floating ? "floating" : "workbench", QString::fromLatin1(id))))
                << floating << QString::fromLatin1(id);
}

// Each tab appearance toggle shows once, checkable, in the tab bar or
// sidebar menu of either window kind; the placement choices stay out. A
// toggle shows the current value and changes it with one notice.
void MenuStructureTest::tabAppearanceTogglesAreClassifiedAndChecked()
{
    QFETCH(bool, floating); QFETCH(QString, id);
    WindowManager manager(WindowManager::Presentation::External);
    if (id == "presentation.toggleWheelExpandRows") {
        auto appearance = manager.tabAppearance(); appearance.multiline = true; appearance.stickyMultiline = true; appearance.showAllRows = false; appearance.stickyShowAllRows = false; appearance.rowExpansion = TabRowExpansion::Push;
        QVERIFY(manager.setTabAppearance(appearance));
    }
    const auto owner = manager.createWindow();
    const auto window = floating ? manager.createWindow(WindowKind::Floating, {}, owner) : owner;
    const auto tab = manager.addTab(window, TabOptions{"Retained", "label", {}});
    const auto tree = describeApplicationMenu(floating ? CommandMenuSurface::FloatingApplication : CommandMenuSurface::Application, &manager, window);
    const bool sidebar = id == "presentation.toggleSidebarTitleClipping";
    const auto* menu = menuAt(tree, {"view", sidebar ? "sidebarAppearance" : "tabBar"}); QVERIFY(menu);
    const QStringList expected = sidebar ? QStringList{"presentation.toggleSidebarIcons", "presentation.toggleSidebarNumbers", "presentation.toggleSidebarTitleClipping"}
        : QStringList{"presentation.toggleIcons", "presentation.toggleNewTabButton", "presentation.toggleNumbers",
            "presentation.toggleTitleClipping", "presentation.toggleMultiline", "presentation.toggleAllRows",
            "presentation.toggleStickyMultiline", "presentation.toggleStickyAllRows", "presentation.toggleWheelExpandRows"};
    QCOMPARE(ids(menu->children), expected);
    QHash<QString, int> occurrences; walk(tree, occurrences);
    for (const auto& command : expected) {
        QCOMPARE(occurrences.value(command), 1);
        QVERIFY(itemWithId(menu->children, command)->action.checkable);
        QVERIFY(applicationMenuExclusion(command).isEmpty()); QVERIFY(floatingMenuExclusion(command).isEmpty());
    }
    for (const auto* placement : {"presentation.setCentralPlacement", "presentation.setPinnedPlacement"}) {
        QVERIFY(!applicationMenuExclusion(QString::fromLatin1(placement)).isEmpty());
        QVERIFY(!floatingMenuExclusion(QString::fromLatin1(placement)).isEmpty());
        QCOMPARE(occurrences.value(QString::fromLatin1(placement)), 0);
    }
    const auto value = [&id](const TabAppearance& appearance) {
        if (id == "presentation.toggleIcons") return appearance.showIcons;
        if (id == "presentation.toggleNewTabButton") return appearance.showNewTabButton;
        if (id == "presentation.toggleNumbers") return appearance.showNumbers;
        if (id == "presentation.toggleTitleClipping") return appearance.clipTitles;
        if (id == "presentation.toggleSidebarTitleClipping") return appearance.clipSidebarTitles;
        if (id == "presentation.toggleMultiline") return appearance.multiline;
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

void MenuStructureTest::wheelRowsRequireMultilineAndResetWithIt_data()
{
    QTest::addColumn<bool>("floating");
    QTest::newRow("workbench") << false; QTest::newRow("floating") << true;
}

// Wheel expansion needs several rows that collapse: it is offered only
// then, and keeps its value, shown but unavailable, with one row again.
void MenuStructureTest::wheelRowsRequireMultilineAndResetWithIt()
{
    QFETCH(bool, floating);
    WindowManager manager(WindowManager::Presentation::External); const auto owner = manager.createWindow();
    const auto window = floating ? manager.createWindow(WindowKind::Floating, {}, owner) : owner;
    const auto tab = manager.addTab(window, TabOptions{"Retained", "label", {}});
    const QString multiline = "presentation.toggleMultiline", wheel = "presentation.toggleWheelExpandRows";
    const auto state = [&](const QString& id) { return stateOf(manager, id, window); };
    QVERIFY(state(multiline).checkable && state(wheel).checkable);
    QCOMPARE(state(multiline).checked, std::optional<bool>(false)); QCOMPARE(state(wheel).checked, std::optional<bool>(false));
    QVERIFY(state(wheel).visible && !state(wheel).enabled);
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.executeInContext(wheel, manager.context(window)));
    QCOMPARE(changes.count(), 0); QVERIFY(!manager.tabAppearance().multiline && !manager.tabAppearance().wheelExpandRows);
    QVERIFY(manager.executeInContext(multiline, manager.context(window)));
    QVERIFY(manager.tabAppearance().multiline); QCOMPARE(state(multiline).checked, std::optional<bool>(true));
    // The wheel needs collapsing rows too (tab strip design 3.4): rows
    // collapse once they are no longer all shown.
    QVERIFY(!state(wheel).enabled);
    auto context = manager.context(window); context.args.insert("visible", false);
    QVERIFY(manager.executeInContext("presentation.toggleAllRows", context));
    QVERIFY(state(wheel).enabled);
    QVERIFY(manager.executeInContext(wheel, manager.context(window)));
    QVERIFY(manager.tabAppearance().wheelExpandRows); QCOMPARE(state(wheel).checked, std::optional<bool>(true));
    QVERIFY(manager.executeInContext(multiline, manager.context(window)));
    QVERIFY(!manager.tabAppearance().multiline);
    // Wheel expansion is kept, shown checked but unavailable with one row.
    QVERIFY(manager.tabAppearance().wheelExpandRows); QCOMPARE(state(wheel).checked, std::optional<bool>(true));
    QVERIFY(state(wheel).visible && !state(wheel).enabled);
    QCoreApplication::processEvents(); QCOMPARE(changes.count(), 4);
    QVERIFY(manager.model().tab(tab)); QVERIFY(manager.model().validate().ok);
}

// Opening a submenu refreshes the commands' state. Done again and again, it
// keeps the parent menu as it was: the same rows, none of them changed,
// the parent's row still highlighted and the menu in its place.
void MenuStructureTest::cascadingMenusKeepTheParentMenu()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto first = manager.createWindow(); manager.addTab(first, TabOptions{"A", "label", {}});
    const auto second = manager.createWindow(); manager.addTab(second, TabOptions{"B", "label", {}});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, first); manager.addTab(floating, TabOptions{"C", "label", {}});
    auto* view = f.show(first); QVERIFY(view);
    auto* parent = openRoot(view, QStringLiteral("window")); QVERIFY(parent);
    const auto rows = [&] {
        QList<QQuickItem*> found, pending{parent->contentItem()};
        while (!pending.isEmpty()) {
            auto* item = pending.takeFirst();
            if (item->property("entry").value<QObject*>()) found.append(item);
            pending += item->childItems();
        }
        return found;
    };
    for (const auto window : {first, second, floating})
        QTRY_VERIFY(namedItem(parent->contentItem(), window.toString(QUuid::WithoutBraces)));
    const auto before = rows();
    std::vector<std::unique_ptr<QSignalSpy>> changes;
    for (auto* row : before) changes.push_back(std::make_unique<QSignalSpy>(row->property("entry").value<QObject*>(), SIGNAL(changed())));
    const auto geometry = parent->geometry();
    const auto opened = [](QQuickWindow* owner) {
        QQuickWindow* menu = nullptr;
        return QTest::qWaitFor([&] { return (menu = popup(owner)); }) && QTest::qWaitForWindowExposed(menu) ? menu : nullptr;
    };
    for (int iteration = 0; iteration < 3; ++iteration) {
        QVERIFY(highlight(parent, QStringLiteral("window.cycle")));
        QTest::keyClick(parent, Qt::Key_Right);
        auto* child = opened(parent); QVERIFY(child);
        QVERIFY(highlight(child, QStringLiteral("window.cycle.family")));
        QTest::keyClick(child, Qt::Key_Right);
        auto* grandchild = opened(child); QVERIFY(grandchild);
        QCOMPARE(rows(), before);
        QCOMPARE(parent->geometry(), geometry);
        QVERIFY(namedItem(parent->contentItem(), QStringLiteral("window.cycle"))->property("highlighted").toBool());
        QTest::keyClick(grandchild, Qt::Key_Left);
        QTRY_VERIFY(!popup(child));
        QTest::keyClick(child, Qt::Key_Left);
        QTRY_VERIFY(!popup(parent));
    }
    for (const auto& spy : changes) QCOMPARE(spy->count(), 0);
    QTest::keyClick(parent, Qt::Key_Escape);
    QTRY_VERIFY(!popup(view));
    QVERIFY(manager.model().validate().ok);
}

void MenuStructureTest::tabBarMenusOfferTheirOwnKindOfBar_data()
{
    QTest::addColumn<bool>("pinned");
    QTest::newRow("central") << false; QTest::newRow("pinned") << true;
}

// A tab bar's menu has the icon and number toggles and the placement of its
// own kind of bar, central or pinned sidebar. Row options follow multiline,
// and the wheel needs rows that fold (tab strip design 3.4).
void MenuStructureTest::tabBarMenusOfferTheirOwnKindOfBar()
{
    QFETCH(bool, pinned);
    WindowManager manager(WindowManager::Presentation::External);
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

void MenuStructureTest::contextMenusMoveTheClickedTabOrPane_data()
{
    QTest::addColumn<bool>("paneMenu");
    QTest::newRow("tab-to-next-window") << false;
    QTest::newRow("pane-to-next-tab") << true;
}

// From the keyboard, the nested move menus of a tab that is not the
// current one, or of a pane that does not have the focus, move what was
// clicked: its content stays, and the rest stays where it was.
void MenuStructureTest::contextMenusMoveTheClickedTabOrPane()
{
    QFETCH(bool, paneMenu);
    QuickFixture f;
    auto& manager = *f.manager;
    const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(900, 600)});
    const auto clickedTab = manager.addTab(source, {QStringLiteral("Clicked")});
    const auto clickedPane = manager.model().tab(clickedTab)->activePane;
    PaneId retained;
    if (paneMenu) retained = manager.splitPane(clickedTab, clickedPane, Placement::Right);
    const auto otherTab = manager.addTab(source, {QStringLiteral("Other")});
    const auto target = paneMenu ? source : manager.createWindow();
    if (paneMenu) { QVERIFY(manager.activateTab(clickedTab)); QVERIFY(manager.focusPane(clickedTab, retained)); }
    else QVERIFY(manager.activateTab(otherTab));
    auto* view = f.show(source); QVERIFY(view);
    QPointer<QQuickItem> content;
    QTRY_VERIFY((content = f.workspace->content(clickedPane)));
    QPoint point;
    if (paneMenu) {
        QTRY_VERIFY(content->window() == view && content->width() > 0);
        point = content->mapToScene(content->boundingRect().center()).toPoint();
    } else {
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        QTRY_VERIFY(dock->group(manager.model().groupForTab(clickedTab)));
        auto* bar = dock->group(manager.model().groupForTab(clickedTab))->tabBar();
        QTRY_VERIFY(!bar->controller().tabRect(bar->controller().indexOf(clickedTab)).isEmpty());
        point = bar->mapToScene(bar->controller().tabRect(bar->controller().indexOf(clickedTab)).center()).toPoint();
    }
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
    QCoreApplication::sendEvent(view, &event);
    QTRY_VERIFY(popup(view));
    auto* menu = popup(view);
    for (const auto& branch : paneMenu ? QStringList{"pane.move", "pane.move.tab"} : QStringList{"tab.move", "tab.move.window"}) {
        QVERIFY2(highlight(menu, branch), qPrintable(branch));
        QTest::keyClick(menu, Qt::Key_Right);
        QTRY_VERIFY(popup(menu));
        menu = popup(menu);
    }
    QVERIFY(highlight(menu, paneMenu ? QStringLiteral("pane.moveToTab.next") : QStringLiteral("workspace.moveTabToWindow.next")));
    QTest::keyClick(menu, Qt::Key_Return);
    if (paneMenu) {
        QTRY_COMPARE(manager.model().tabForPane(clickedPane), otherTab);
        QCOMPARE(manager.model().panes(clickedTab), QVector<PaneId>{retained});
        QCOMPARE(manager.model().tab(otherTab)->activePane, clickedPane);
    } else {
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(clickedTab))->windowId, target);
        QCOMPARE(manager.model().group(manager.model().groupForTab(otherTab))->windowId, source);
    }
    QCOMPARE(f.workspace->content(clickedPane), content.data());
    QVERIFY(manager.model().validate().ok);
    QTRY_VERIFY(!popup(view));
}

// A floating window's chrome holds only its menu, title and window
// controls, on one row, without the workspace toolbar or a status bar.
void MenuStructureTest::floatingChromeHasOnlyItsLocalStrips()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto owner = manager.createWindow(); manager.addTab(owner, {QStringLiteral("Owner")});
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    manager.addTab(floating, {QStringLiteral("Floating")});
    auto* view = f.show(floating); QVERIFY(view);
    QPointer<quick::CommandStripItem> menu, title, controls;
    QTRY_VERIFY((menu = stripItem(view, "floating-menu")) && (title = stripItem(view, "title"))
                && (controls = stripItem(view, "caption-controls")));
    QTRY_VERIFY(menu->isVisible() && title->isVisible() && controls->isVisible());
    QCOMPARE(qRound(menu->mapToScene(QPointF()).y()), qRound(title->mapToScene(QPointF()).y()));
    QCOMPARE(qRound(controls->mapToScene(QPointF()).y()), qRound(title->mapToScene(QPointF()).y()));
    QVERIFY(!stripItem(view, "workspace")); QVERIFY(!stripItem(view, "menu"));
    auto* status = view->contentItem()->findChild<quick::StatusBarItem*>();
    QVERIFY(!status || !status->isVisible());
}

// A root menu registered late shows in the menu bar and in the menu
// strip's customization, and a root hidden there before stays hidden.
void MenuStructureTest::lateRootMenusJoinTheMenuStripCustomization()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow(); manager.addTab(window, {QStringLiteral("One")});
    auto* view = f.show(window); QVERIFY(view);
    QVERIFY(manager.setToolbarItemVisible(window, "menu", "view", false));
    QVERIFY(manager.commands().add({"extension.top", "Inspect", "宿主", {}, {}, [](const CommandContext&) { return true; }, {"审计"}, 10}));
    auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
    const auto root = QStringLiteral("extension.审计");
    QTRY_VERIFY(namedItem(bar, root) && namedItem(bar, root)->isVisible());
    QTRY_VERIFY(!namedItem(bar, QStringLiteral("view")) || !namedItem(bar, QStringLiteral("view"))->isVisible());
    QCOMPARE(manager.toolbarState(window, "menu")->hiddenItems, QStringList{"view"});
    QVERIFY(manager.setToolbarsLocked(window, false));
    QPointer<quick::CommandStripItem> strip;
    QTRY_VERIFY((strip = stripItem(view, "menu")));
    auto* more = strip->findChild<quick::ButtonItem*>("StripOverflowButton"); QVERIFY(more);
    QTRY_VERIFY(more->isVisible() && qRound(more->x() + more->width()) == qRound(strip->width()));
    native_input::mouse(view, more->mapToScene(more->boundingRect().center()).toPoint(), true);
    QTRY_VERIFY(popup(view));
    auto* options = popup(view);
    QVERIFY(highlight(options, QStringLiteral("StripCustomizeMenu")));
    QTest::keyClick(options, Qt::Key_Right);
    QTRY_VERIFY(popup(options));
    auto* customize = popup(options); QVERIFY(QTest::qWaitForWindowExposed(customize));
    QQuickItem* audit = nullptr;
    QTRY_VERIFY((audit = namedItem(customize->contentItem(), root)));
    QVERIFY(audit->property("checked").toBool());
    auto* hidden = namedItem(customize->contentItem(), QStringLiteral("view")); QVERIFY(hidden);
    QVERIFY(!hidden->property("checked").toBool());
    QTest::keyClick(customize, Qt::Key_Escape);
    QTest::keyClick(options, Qt::Key_Escape);
    QTRY_VERIFY(!popup(view));
    QCOMPARE(manager.toolbarState(window, "menu")->hiddenItems, QStringList{"view"});
}

// Closing a window from its own menu releases the window and its menus.
// Promoting and demoting a window again and again renames its one menu
// strip for the kind, piles nothing up and keeps the content; closing the
// window releases the strip.
void MenuStructureTest::menusGoWithTheirWindowAndItsKind()
{
    QuickFixture f;
    auto& manager = *f.manager;
    const auto root = manager.createWindow(); manager.addTab(root, {QStringLiteral("Root")});
    const auto closed = manager.createWindow(); manager.addTab(closed, {QStringLiteral("Closed")});
    const QPointer<QQuickWindow> closedView = f.show(closed); QVERIFY(closedView);
    const QPointer<QQuickItem> closedBar = namedItem(closedView->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(closedBar);
    auto* file = openRoot(closedView, QStringLiteral("file")); QVERIFY(file);
    auto* close = namedItem(file->contentItem(), QStringLiteral("window.close")); QVERIFY(close);
    QTest::mouseClick(file, Qt::LeftButton, Qt::NoModifier, close->mapToScene(close->boundingRect().center()).toPoint());
    QTRY_VERIFY(!manager.model().window(closed));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!closedView); QVERIFY(!closedBar); QVERIFY(manager.model().window(root));

    const auto tab = manager.addTab(root, {QStringLiteral("Movable")});
    const auto pane = manager.model().tab(tab)->activePane;
    QPointer<QQuickItem> content;
    QTRY_VERIFY((content = f.workspace->content(pane)));
    const auto floating = manager.detachTab(tab); QVERIFY(!floating.isNull());
    const auto strip = [&](const QString& id) {
        auto* view = f.workspace->window(floating);
        return view ? stripItem(view, id) : nullptr;
    };
    QVector<QPair<qsizetype, qsizetype>> objects;
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(manager.promoteWindow(floating));
        QPointer<quick::CommandStripItem> menuStrip;
        QTRY_VERIFY((menuStrip = strip("menu")));
        QVERIFY(manager.demoteWindow(floating, root));
        QTRY_VERIFY(strip("floating-menu"));
        // One menu strip serves both kinds, and nothing piles up.
        QCOMPARE(strip("floating-menu"), menuStrip.data());
        QVERIFY(!strip("menu"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto* view = f.workspace->window(floating);
        objects.append({view->findChildren<quick::MenuEntry*>().size(),
                        view->contentItem()->findChildren<quick::CommandStripItem*>().size()});
        QCOMPARE(f.workspace->content(pane), content.data());
        QCOMPARE(manager.model().tab(tab)->activePane, pane);
        QCOMPARE(manager.model().window(floating)->kind, WindowKind::Floating);
    }
    QCOMPARE(objects.last(), objects.first());
    QVERIFY(manager.promoteWindow(floating));
    QPointer<quick::CommandStripItem> last;
    QTRY_VERIFY((last = strip("menu")));
    QVERIFY(manager.requestCloseWindow(floating));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!last);
    QVERIFY(manager.model().window(root)); QVERIFY(manager.model().validate().ok);
}

void MenuStructureTest::aChosenCommandIsDroppedWithItsWorkspace_data()
{
    QTest::addColumn<bool>("dropped");
    QTest::newRow("kept") << false; QTest::newRow("dropped") << true;
}

// A menu runs its choice once the event that chose it has returned. If the
// host deletes the workspace and its manager in between, the choice goes
// with them; otherwise it runs once.
void MenuStructureTest::aChosenCommandIsDroppedWithItsWorkspace()
{
    QFETCH(bool, dropped);
    QuickFixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow(); manager.addTab(window, {QStringLiteral("One")});
    int executions = 0;
    QVERIFY(manager.commands().add({"宿主.检查", "检查宿主", "宿主", {}, {},
        [&](const CommandContext&) { ++executions; return true; }, {"tools"}, 10}));
    auto* view = f.show(window); QVERIFY(view);
    auto* menu = openRoot(view, QStringLiteral("tools")); QVERIFY(menu);
    QVERIFY(highlight(menu, QStringLiteral("宿主.检查")));
    // Delivered directly, so that no events are processed after the choice.
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent key(type, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(menu, &key);
    }
    QCOMPARE(executions, 0);
    if (dropped) {
        const QPointer<WindowManager> owner = f.manager.get();
        f.workspace.reset(); f.manager.reset();
        QVERIFY(!owner);
    }
    QTest::qWait(50);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(executions, dropped ? 0 : 1);
}

QTEST_MAIN(MenuStructureTest)
#include "menu_structure_test.moc"
