// SPDX-License-Identifier: MIT
#include "menu_definition.hpp"
#include <QCoreApplication>

namespace window_system {
namespace {

using Item = CommandMenuItem;
using Items = QVector<Item>;
Item command(QString id, int order = 0) { return Item::action(std::move(id), order); }
Item command(const char* id, int order = 0) { return command(QString::fromUtf8(id), order); }
Item group(const char* id, const char* pathKey, const char* title, Items children, int order = 0)
{
    return {QString::fromUtf8(id), QString::fromUtf8(title), std::move(children), order, false, QString::fromUtf8(pathKey)};
}
Item separator(int order = 0) { return {{}, {}, {}, order, false}; }
Items directions(const char* prefix)
{
    Items result;
    for (const auto* direction : {"left", "right", "up", "down"})
        result.append(command(QString::fromLatin1(prefix) + QString::fromLatin1(direction)));
    return result;
}
Items joined(Items first, const Items& second)
{
    first += second;
    return first;
}
Items tabMoveItems(bool includeConversions)
{
    Items result{command("workspace.detachFloating"), command("workspace.detachWorkbench"), command("workspace.moveTabToWindow"),
        separator()};
    result += directions("workspace.moveTabToGroup.");
    result += {separator(), command("workspace.reorderTab.previous"), command("workspace.reorderTab.next")};
    if (includeConversions)
        result += {separator(), command("tab.convertToGroup"), command("tab.moveIntoTab")};
    return result;
}
Items sorting()
{
    return {command("group.sort.alphabeticalAscending"), command("group.sort.alphabeticalDescending"), separator(),
        command("group.sort.openedAscending"), command("group.sort.openedDescending"), separator(),
        command("group.sort.visitedAscending"), command("group.sort.visitedDescending")};
}
Items floatingItems(Items items)
{
    for (auto iterator = items.begin(); iterator != items.end();) {
        if (iterator->command && excludedInFloatingMenu(iterator->id)) iterator = items.erase(iterator);
        else {
            iterator->children = floatingItems(std::move(iterator->children));
            ++iterator;
        }
    }
    return items;
}
void collectCommands(const Items& items, QStringList& result)
{
    for (const auto& item : items) {
        if (item.command) result.append(item.id);
        else collectCommands(item.children, result);
    }
}

} // namespace

const QVector<CommandMenuItem>& commandMenuDefinition(CommandMenuSurface surface)
{
    static const Items application = {
        group("file", "file", QT_TRANSLATE_NOOP("WindowSystem", "&File"), {
            group("file.newTab", "newTab", QT_TRANSLATE_NOOP("WindowSystem", "New tab"), {}, 10),
            command("window.new", 20), separator(30), separator(50),
            command("window.settings", 55), command("preferences.openKeyboardShortcuts", 60), separator(70),
            command("workspace.closeTab", 75), command("window.close", 80), separator(90)}, 10),
        group("edit", "edit", QT_TRANSLATE_NOOP("WindowSystem", "&Edit"), {
            separator(30), separator(60)}, 20),
        group("view", "view", QT_TRANSLATE_NOOP("WindowSystem", "&View"), {
            command("workbench.showCommandPalette", 10), separator(20),
            command("workbench.action.zoomIn", 30), command("workbench.action.zoomOut", 35),
            command("workbench.action.zoomReset", 40), separator(50),
            command("window.toolbars.toggle", 60), command("window.statusBar.toggle", 65),
            command("window.tabBars.toggle", 70), command("window.sideBars.toggle", 75), separator(80),
            command("window.fullscreen.toggle", 90), command("window.fullscreen.group", 92),
            command("window.fullscreen.pane", 94), command("window.zen.toggle", 96),
            command("window.fullscreen.exit", 98)}, 30),
        group("window", "window", QT_TRANSLATE_NOOP("WindowSystem", "&Window"), {
            command("window.minimize", 10), command("window.maximize", 15), command("window.restore", 20), separator(30),
            group("window.splitPane", "splitPane", QT_TRANSLATE_NOOP("WindowSystem", "Split pane"),
                joined(directions("pane.split."), {separator(), command("pane.close")}), 35),
            group("window.moveTab", "moveTab", QT_TRANSLATE_NOOP("WindowSystem", "Move tab"), tabMoveItems(false), 40),
            group("window.tabGroup", "tabGroup", QT_TRANSLATE_NOOP("WindowSystem", "Tab group"),
                joined(directions("workspace.splitGroup."), {separator(),
                    command("group.detachFloating"), command("group.detachWorkbench"), command("group.moveWindow"), separator(),
                    command("group.merge"), command("group.close")}), 45),
            separator(50),
            command("workspace.previousTab", 55), command("workspace.nextTab", 60), command("workspace.nextAttention", 65),
            group("window.focusPane", "focusPane", QT_TRANSLATE_NOOP("WindowSystem", "Switch pane"),
                joined(directions("pane.focus."), joined({separator()}, directions("workspace.focusGroup."))), 70),
            command("window.select", 75), command("window.focusOwner", 80), separator(85),
            command("window.promote", 90), command("window.redock", 92), command("window.reassignFamily", 94),
            command("window.demote", 96), command("window.moveAllTabs", 98)}, 80),
        group("help", "help", QT_TRANSLATE_NOOP("WindowSystem", "&Help"), {}, 90)};
    static const Items floating = floatingItems(application);
    static const Items tab = {
        command("workspace.closeTab"),
        group("tab.closeRange", "closeTabs", QT_TRANSLATE_NOOP("WindowSystem", "Close tabs"), {
            command("workspace.closeTabs.others"), command("workspace.closeTabs.left"),
            command("workspace.closeTabs.right"), command("workspace.closeTabs.all")}),
        separator(),
        command("tab.rename"), command("tab.stick"), command("tab.unstick"), command("tab.color.set"),
        command("workspace.pinTab"), command("workspace.unpinTab"),
        separator(),
        command("tabFolder.new"), command("tabFolder.addTab"), command("tabFolder.removeTab"),
        separator(),
        group("tab.move", "moveTab", QT_TRANSLATE_NOOP("WindowSystem", "Move tab"), tabMoveItems(true)),
        group("tab.sidebar", "tabSidebar", QT_TRANSLATE_NOOP("WindowSystem", "Sidebar"),
            joined({command("workspace.pinEdge"), command("workspace.unpinEdge"), separator()},
                joined(directions("workspace.hideToEdge."),
                    {separator(), command("tab.peek.setSize"), command("tab.peek.resetSize")})))};
    static const Items tabGroup = {
        command("group.rename"),
        group("group.sort", "sortGroup", QT_TRANSLATE_NOOP("WindowSystem", "Sort tabs"), sorting()),
        command("tabFolder.collapseAll"), command("tabFolder.expandAll"),
        separator(),
        group("group.create", "createGroup", QT_TRANSLATE_NOOP("WindowSystem", "Split tab group"), directions("workspace.splitGroup.")),
        group("group.move", "moveGroup", QT_TRANSLATE_NOOP("WindowSystem", "Move tab group"), {
            command("group.detachFloating"), command("group.detachWorkbench"), command("group.moveWindow"), separator(),
            command("group.moveToGroup"), command("group.swap"), command("group.merge"), separator(),
            command("workspace.pinGroup"), command("workspace.unpinGroup"), command("workspace.restoreGroupToCenter"),
            command("workspace.pinEdge"), command("workspace.unpinEdge")}),
        group("group.convert", "convertGroup", QT_TRANSLATE_NOOP("WindowSystem", "Convert tab group"), {
            command("group.convertToTab"), command("group.moveIntoTab"), command("group.convertToFolder")}),
        separator(),
        command("group.close")};
    static const Items tabFolder = {
        command("tabFolder.newTab"), command("tabFolder.toggleCollapsed"), separator(),
        command("tabFolder.rename"), command("tabFolder.setColor"), command("tabFolder.setIcon"), separator(),
        group("tabFolder.move", "moveFolder", QT_TRANSLATE_NOOP("WindowSystem", "Move folder"),
            joined({command("tabFolder.detachFloating"), command("tabFolder.detachWorkbench"), command("tabFolder.moveWindow"), separator()},
                joined(directions("tabFolder.move."),
                    {separator(), command("tabFolder.moveBackward"), command("tabFolder.moveForward"), separator(), command("tabFolder.merge")}))),
        group("tabFolder.convert", "convertFolder", QT_TRANSLATE_NOOP("WindowSystem", "Split into tab group"), directions("tabFolder.convertToGroup.")),
        separator(),
        command("tabFolder.ungroup"), command("tabFolder.close")};
    static const Items pane = {
        group("pane.split", "splitPane", QT_TRANSLATE_NOOP("WindowSystem", "Split pane"), directions("pane.split.")),
        group("pane.move", "movePane", QT_TRANSLATE_NOOP("WindowSystem", "Move pane"),
            joined({command("pane.extractToTab"), command("pane.extractFloating"), command("pane.extractWorkbench"),
                command("pane.moveToWindow"), command("pane.moveToTab"), separator()},
                directions("pane.swap."))),
        command("pane.close")};
    static const Items window = {
        command("window.select"), command("window.focusOwner"), separator(),
        command("window.promote"), command("window.redock"), command("window.reassignFamily"),
        command("window.demote"), command("window.moveAllTabs"), separator(),
        command("window.settings"), command("window.close")};
    switch (surface) {
    case CommandMenuSurface::Application: return application;
    case CommandMenuSurface::FloatingApplication: return floating;
    case CommandMenuSurface::Tab: return tab;
    case CommandMenuSurface::Group: return tabGroup;
    case CommandMenuSurface::TabFolder: return tabFolder;
    case CommandMenuSurface::Pane: return pane;
    case CommandMenuSurface::Window: return window;
    }
    return application;
}

QStringList declaredMenuCommands(CommandMenuSurface surface)
{
    QStringList result; collectCommands(commandMenuDefinition(surface), result); return result;
}

bool excludedInFloatingMenu(const QString& id)
{
    return id == "application.exit" || id == "layout.save" || id == "layout.reset"
        || id == "window.new" || id == "window.statusBar.toggle" || id == "window.demote";
}

} // namespace window_system
