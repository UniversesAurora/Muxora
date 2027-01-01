// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "window_manager_p.hpp"
#include "commands/menu_definition.hpp"
#include "commands/tab_presentation_commands.hpp"
#include "dialogs.hpp"
#include <QPointer>

namespace window_system {
QVector<QPair<QString, QString>> tabFolderIcons()
{
    static constexpr QPair<const char*, const char*> icons[] = {
        {"", QT_TRANSLATE_NOOP("WindowSystem", "Dot")}, {"folder", QT_TRANSLATE_NOOP("WindowSystem", "Folder")},
        {"star", QT_TRANSLATE_NOOP("WindowSystem", "Star")}, {"bookmark", QT_TRANSLATE_NOOP("WindowSystem", "Bookmark")},
        {"terminal", QT_TRANSLATE_NOOP("WindowSystem", "Terminal")}, {"server", QT_TRANSLATE_NOOP("WindowSystem", "Server")},
        {"computer", QT_TRANSLATE_NOOP("WindowSystem", "Computer")}, {"drive", QT_TRANSLATE_NOOP("WindowSystem", "Drive")},
        {"network", QT_TRANSLATE_NOOP("WindowSystem", "Network")}, {"browser", QT_TRANSLATE_NOOP("WindowSystem", "Globe")},
        {"file", QT_TRANSLATE_NOOP("WindowSystem", "Document")}, {"edit", QT_TRANSLATE_NOOP("WindowSystem", "Pencil")},
        {"settings", QT_TRANSLATE_NOOP("WindowSystem", "Gear")}, {"search", QT_TRANSLATE_NOOP("WindowSystem", "Magnifier")},
        {"key", QT_TRANSLATE_NOOP("WindowSystem", "Key")}, {"lock", QT_TRANSLATE_NOOP("WindowSystem", "Lock")},
        {"eye", QT_TRANSLATE_NOOP("WindowSystem", "Eye")}, {"bell", QT_TRANSLATE_NOOP("WindowSystem", "Bell")}};
    QVector<QPair<QString, QString>> result;
    for (const auto& [icon, title] : icons)
        result.append({QString::fromLatin1(icon), QCoreApplication::translate("WindowSystem", title)});
    return result;
}

// Tab folder commands. Each acts on the folder named by
// the "folder" argument, or else on the context tab's folder.
void WindowManager::registerTabFolderCommands()
{
    const auto add = [this](QString id, QString title, std::function<bool(const CommandContext&)> run,
                            std::function<bool(const CommandContext&)> enabled,
                            QVector<CommandArgument> arguments = {}) {
        d->commands.add({.id = std::move(id), .title = std::move(title), .category = QStringLiteral("layout"),
                         .enabled = std::move(enabled), .execute = std::move(run), .arguments = std::move(arguments)});
    };
    const CommandArgument argFolder{QStringLiteral("folder"), CommandArgument::Type::Id,
        QCoreApplication::translate("WindowSystem", "Tab folder ID; defaults to the current tab's folder.")};
    const CommandArgument argTargetFolder{QStringLiteral("targetFolder"), CommandArgument::Type::Id,
        QCoreApplication::translate("WindowSystem", "Target tab folder ID; asks when omitted.")};
    QStringList iconNames;
    for (const auto& [icon, title] : tabFolderIcons()) iconNames.append(icon);
    const auto folderOf = [this](const CommandContext& c) -> FolderId {
        if (c.args.contains("folder")) return c.args.value("folder").toUuid();
        const auto* tab = d->model.tab(c.tab);
        return tab ? tab->folder : FolderId{};
    };
    const auto inFolder = [this, folderOf](const CommandContext& c) { return d->model.folder(folderOf(c)) != nullptr; };
    // A tab that may join a folder: in a visible strip and not sticky.
    const auto foldable = [this](const CommandContext& c) {
        const auto* group = d->model.group(d->model.groupForTab(c.tab));
        return group && group->location != GroupLocation::AutoHide && !d->model.isTabSticky(c.tab);
    };
    const auto groupOf = [this](const CommandContext& c) {
        return c.group.isNull() ? d->model.groupForTab(c.tab) : c.group;
    };
    const auto changeFolder = [this, folderOf](const CommandContext& c, const std::function<void(TabFolderRecord&)>& change) {
        const auto* record = d->model.folder(folderOf(c));
        if (!record) return false;
        auto changed = *record; change(changed);
        return updateTabFolder(changed);
    };
    // Where it is shown, or else in a dialog.
    const auto askForName = [this](const CommandContext& c, FolderId id) {
        const auto* record = d->model.folder(id);
        if (!record) return false;
        if (d->nameInPlace && d->nameInPlace(d->model.group(d->model.groupForFolder(id))->windowId, id)) return true;
        const QPointer<WindowManager> owner(this);
        return askForText(*this, c.window, QStringLiteral("RenameFolderDialog"), QCoreApplication::translate("WindowSystem", "Rename tab folder…"),
            QCoreApplication::translate("WindowSystem", "Tab folder name (empty for none)"), record->name,
            [owner, id] { return owner && owner->model().folder(id); },
            [owner, id](const QString& name) {
                const auto* folder = owner ? owner->model().folder(id) : nullptr;
                if (!folder) return;
                auto changed = *folder; changed.name = name;
                owner->updateTabFolder(changed);
            });
    };
    // Offers the strip's other folders; each runs the command again with its
    // targetFolder.
    const auto offerFolders = [this](const CommandContext& c, const QString& command, GroupId groupId, FolderId except) {
        CommandChoices choices;
        if (const auto* group = d->model.group(groupId))
            for (const auto& folder : group->folders) if (folder.id != except)
                choices.append({{tabFolderDisplayName(folder.id)}, {{"targetFolder", folder.id}}});
        offerChoices(c, command, choices);
        return !choices.isEmpty();
    };
    // Making and editing.
    add("tabFolder.new", QCoreApplication::translate("WindowSystem", "Add to new tab folder"), [this, askForName](const CommandContext& c) {
        QVector<TabId> tabs;
        if (c.args.contains("tabs")) for (const auto& value : c.args.value("tabs").toList()) tabs.append(value.toUuid());
        else tabs.append(c.tab);
        const auto folder = createTabFolder(tabs, c.args.value("name").toString(), c.args.value("color").toString());
        if (!folder.isNull() && !c.args.contains("name")) askForName(c, folder);
        return !folder.isNull();
    }, foldable,
        {{QStringLiteral("tabs"), CommandArgument::Type::List,
          QCoreApplication::translate("WindowSystem", "Array of tab IDs to place in the new folder; defaults to the current tab.")},
         {QStringLiteral("name"), CommandArgument::Type::Text,
          QCoreApplication::translate("WindowSystem", "Name for the new tab folder; asks when omitted.")},
         {QStringLiteral("color"), CommandArgument::Type::Id,
          QCoreApplication::translate("WindowSystem", "Tab color preset ID; empty for automatic.")}});
    add("tabFolder.addTab", QCoreApplication::translate("WindowSystem", "Add to tab folder…"), [this, offerFolders](const CommandContext& c) {
        const auto* tab = d->model.tab(c.tab);
        if (!tab) return false;
        if (c.args.contains("targetFolder")) return addTabToFolder(c.tab, c.args.value("targetFolder").toUuid());
        return offerFolders(c, "tabFolder.addTab", d->model.groupForTab(c.tab), tab->folder);
    }, [this, foldable](const CommandContext& c) {
        const auto* group = d->model.group(d->model.groupForTab(c.tab));
        const auto* tab = d->model.tab(c.tab);
        return foldable(c) && group && tab && group->folders.size() > (tab->folder.isNull() ? 0 : 1);
    }, {argTargetFolder});
    add("tabFolder.removeTab", QCoreApplication::translate("WindowSystem", "Remove from tab folder"),
        [this](const CommandContext& c) { return removeTabFromFolder(c.tab); },
        [this](const CommandContext& c) { const auto* tab = d->model.tab(c.tab); return tab && !tab->folder.isNull(); });
    add("tabFolder.rename", QCoreApplication::translate("WindowSystem", "Rename tab folder…"), [folderOf, changeFolder, askForName](const CommandContext& c) {
        if (c.args.contains("name")) {
            const auto name = c.args.value("name").toString();
            return changeFolder(c, [&](TabFolderRecord& folder) { folder.name = name; });
        }
        return askForName(c, folderOf(c));
    }, inFolder,
        {argFolder,
         {QStringLiteral("name"), CommandArgument::Type::Text,
          QCoreApplication::translate("WindowSystem", "New tab folder name (empty for none); asks when omitted.")}});
    add("tabFolder.setColor", QCoreApplication::translate("WindowSystem", "Folder color…"), [this, changeFolder](const CommandContext& c) {
        if (!c.args.contains("color")) {
            offerChoices(c, "tabFolder.setColor", tabColorChoices(this, QCoreApplication::translate("WindowSystem", "Automatic color")));
            return true;
        }
        const auto color = c.args.value("color").toString();
        return changeFolder(c, [&](TabFolderRecord& folder) { folder.colorId = color; });
    }, inFolder,
        {argFolder,
         {QStringLiteral("color"), CommandArgument::Type::Id,
          QCoreApplication::translate("WindowSystem", "Tab color preset ID (empty for automatic); asks when omitted.")}});
    add("tabFolder.setIcon", QCoreApplication::translate("WindowSystem", "Folder icon…"), [this, changeFolder](const CommandContext& c) {
        if (!c.args.contains("icon")) {
            CommandChoices choices;
            for (const auto& [icon, title] : tabFolderIcons()) choices.append({{title}, {{"icon", icon}}});
            offerChoices(c, "tabFolder.setIcon", choices);
            return true;
        }
        const auto icon = c.args.value("icon").toString();
        return changeFolder(c, [&](TabFolderRecord& folder) { folder.icon = icon; });
    }, inFolder,
        {argFolder,
         {QStringLiteral("icon"), CommandArgument::Type::Text,
          QCoreApplication::translate("WindowSystem", "Folder icon name (empty for dot); asks when omitted."), iconNames}});
    add("tabFolder.toggleCollapsed", QCoreApplication::translate("WindowSystem", "Collapse or expand folder"), [changeFolder](const CommandContext& c) {
        return changeFolder(c, [](TabFolderRecord& folder) { folder.collapsed = !folder.collapsed; });
    }, inFolder, {argFolder});
    for (const bool collapse : {true, false})
        add(collapse ? "tabFolder.collapseAll" : "tabFolder.expandAll",
            collapse ? QCoreApplication::translate("WindowSystem", "Collapse all tab folders")
                     : QCoreApplication::translate("WindowSystem", "Expand all tab folders"),
            [this, groupOf, collapse](const CommandContext& c) {
                const auto* group = d->model.group(groupOf(c));
                if (!group) return false;
                for (auto folder : QVector<TabFolderRecord>(group->folders)) {
                    folder.collapsed = collapse;
                    if (!updateTabFolder(folder)) return false;
                }
                return true;
            }, [this, groupOf](const CommandContext& c) { const auto* group = d->model.group(groupOf(c)); return group && !group->folders.isEmpty(); });
    add("tabFolder.newTab", QCoreApplication::translate("WindowSystem", "New tab in folder"), [this, folderOf](const CommandContext& c) {
        const auto folder = folderOf(c);
        const auto* group = d->model.group(d->model.groupForFolder(folder));
        return group && requestNewTab(group->windowId, group->id, {}, folder);
    }, inFolder, {argFolder});
    add("tabFolder.ungroup", QCoreApplication::translate("WindowSystem", "Ungroup folder"),
        [this, folderOf](const CommandContext& c) { return ungroupTabFolder(folderOf(c)); }, inFolder, {argFolder});
    add("tabFolder.close", QCoreApplication::translate("WindowSystem", "Close folder"),
        [this, folderOf](const CommandContext& c) { return closeTabFolder(folderOf(c)); }, inFolder, {argFolder});

    // Moving within the strip, between groups and windows.
    for (const bool forward : {false, true})
        add(forward ? "tabFolder.moveForward" : "tabFolder.moveBackward",
            forward ? QCoreApplication::translate("WindowSystem", "Move folder right") : QCoreApplication::translate("WindowSystem", "Move folder left"),
            [this, folderOf, forward](const CommandContext& c) { return moveTabFolder(folderOf(c), forward ? 1 : -1); }, inFolder, {argFolder});
    struct Direction { const char* id; Placement direction; const char* move; const char* convert; };
    static constexpr Direction directions[] = {
        {"left", Placement::Left, QT_TRANSLATE_NOOP("WindowSystem", "Move to left tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Split into left tab group")},
        {"right", Placement::Right, QT_TRANSLATE_NOOP("WindowSystem", "Move to right tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Split into right tab group")},
        {"up", Placement::Top, QT_TRANSLATE_NOOP("WindowSystem", "Move to upper tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Split into upper tab group")},
        {"down", Placement::Bottom, QT_TRANSLATE_NOOP("WindowSystem", "Move to lower tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Split into lower tab group")}};
    static constexpr const char* intoGroup[] = {
        QT_TRANSLATE_NOOP("WindowSystem", "Convert tab group to folder in left group"), QT_TRANSLATE_NOOP("WindowSystem", "Convert tab group to folder in right group"),
        QT_TRANSLATE_NOOP("WindowSystem", "Convert tab group to folder in upper group"), QT_TRANSLATE_NOOP("WindowSystem", "Convert tab group to folder in lower group")};
    for (int index = 0; index < 4; ++index) {
        const auto& direction = directions[index];
        // The adjacent group is found from the folder's first tab, as for tabs.
        const auto target = [this, folderOf, direction](const CommandContext& c) {
            const auto tabs = d->model.folderTabs(folderOf(c));
            return tabs.isEmpty() ? GroupId{} : adjacentGroup(tabs.first(), direction.direction);
        };
        add(QStringLiteral("tabFolder.move.") + direction.id, QCoreApplication::translate("WindowSystem", direction.move),
            [this, folderOf, target](const CommandContext& c) { const auto group = target(c); return !group.isNull() && moveTabFolderToGroup(folderOf(c), group); },
            [target](const CommandContext& c) { return !target(c).isNull(); }, {argFolder});
        add(QStringLiteral("tabFolder.convertToGroup.") + direction.id, QCoreApplication::translate("WindowSystem", direction.convert),
            [this, folderOf, direction](const CommandContext& c) { return !convertTabFolderToGroup(folderOf(c), direction.direction).isNull(); }, inFolder, {argFolder});
        add(QStringLiteral("group.convertToFolder.") + direction.id, QCoreApplication::translate("WindowSystem", intoGroup[index]),
            [this, groupOf, direction](const CommandContext& c) {
                const auto group = adjacentVisibleGroup(groupOf(c), direction.direction);
                return !group.isNull() && !convertGroupToFolder(groupOf(c), group).isNull();
            }, [this, groupOf, direction](const CommandContext& c) { return !adjacentVisibleGroup(groupOf(c), direction.direction).isNull(); });
    }
    const auto hasWindow = [this, inFolder](const CommandContext& c) { return inFolder(c) && d->model.windowOrder().size() > 1; };
    for (const bool forward : {false, true})
        add(forward ? "tabFolder.moveWindow.next" : "tabFolder.moveWindow.previous",
            forward ? QCoreApplication::translate("WindowSystem", "Move tab folder to next window") : QCoreApplication::translate("WindowSystem", "Move tab folder to previous window"),
            [this, folderOf, forward](const CommandContext& c) {
                const auto* group = d->model.group(d->model.groupForFolder(folderOf(c)));
                const auto target = group ? adjacentWindow(group->windowId, forward) : WindowId{};
                return !target.isNull() && moveTabFolderToWindow(folderOf(c), target);
            }, hasWindow, {argFolder});
    add("tabFolder.moveWindow", QCoreApplication::translate("WindowSystem", "Move to another window…"), [this, folderOf](const CommandContext& c) {
        if (c.args.contains("targetWindow")) return moveTabFolderToWindow(folderOf(c), c.args.value("targetWindow").toUuid());
        const auto* group = d->model.group(d->model.groupForFolder(folderOf(c)));
        if (!group) return false;
        CommandChoices choices;
        for (const auto id : d->model.windowOrder()) if (id != group->windowId) choices.append({{windowCaption(id)}, {{"targetWindow", id}}});
        offerChoices(c, "tabFolder.moveWindow", choices);
        return !choices.isEmpty();
    }, hasWindow,
        {argFolder,
         {QStringLiteral("targetWindow"), CommandArgument::Type::Id,
          QCoreApplication::translate("WindowSystem", "Target window ID; asks when omitted.")}});
    for (const bool floating : {true, false})
        add(floating ? "tabFolder.detachFloating" : "tabFolder.detachWorkbench",
            floating ? QCoreApplication::translate("WindowSystem", "Move to floating window") : QCoreApplication::translate("WindowSystem", "Move to new window"),
            [this, folderOf, floating](const CommandContext& c) { return !detachTabFolder(folderOf(c), floating ? WindowKind::Floating : WindowKind::Workbench).isNull(); },
            inFolder, {argFolder});
    const auto hasOther = [this, folderOf](const CommandContext& c) { return !adjacentTabFolder(folderOf(c), true).isNull(); };
    for (const bool forward : {false, true})
        add(forward ? "tabFolder.merge.next" : "tabFolder.merge.previous",
            forward ? QCoreApplication::translate("WindowSystem", "Merge into next folder") : QCoreApplication::translate("WindowSystem", "Merge into previous folder"),
            [this, folderOf, forward](const CommandContext& c) {
                const auto target = adjacentTabFolder(folderOf(c), forward);
                return !target.isNull() && mergeTabFolders(folderOf(c), target);
            }, hasOther, {argFolder});
    add("tabFolder.merge", QCoreApplication::translate("WindowSystem", "Merge into another folder…"), [this, folderOf, offerFolders](const CommandContext& c) {
        if (c.args.contains("targetFolder")) return mergeTabFolders(folderOf(c), c.args.value("targetFolder").toUuid());
        return offerFolders(c, "tabFolder.merge", d->model.groupForFolder(folderOf(c)), folderOf(c));
    }, hasOther, {argFolder, argTargetFolder});
    // Switching: the first tab of the next or previous folder, expanded.
    for (const bool forward : {false, true})
        add(forward ? "tabFolder.focus.next" : "tabFolder.focus.previous",
            forward ? QCoreApplication::translate("WindowSystem", "Focus next tab folder") : QCoreApplication::translate("WindowSystem", "Focus previous tab folder"),
            [this, folderOf, groupOf, forward](const CommandContext& c) {
                auto target = folderOf(c);
                if (!target.isNull()) target = adjacentTabFolder(target, forward);
                else if (const auto* group = d->model.group(groupOf(c)); group && !group->folders.isEmpty()) {
                    // From a tab outside any folder: the nearest folder that way.
                    const int at = int(group->tabs.indexOf(c.tab));
                    for (int step = 1; step <= group->tabs.size() && target.isNull(); ++step) {
                        const int index = (at + (forward ? step : -step) + int(group->tabs.size()) * 2) % int(group->tabs.size());
                        target = d->model.tab(group->tabs.at(index))->folder;
                    }
                }
                const auto* record = d->model.folder(target);
                if (!record) return false;
                if (record->collapsed) { auto expanded = *record; expanded.collapsed = false; if (!updateTabFolder(expanded)) return false; }
                const auto tabs = d->model.folderTabs(target);
                return !tabs.isEmpty() && activateTab(tabs.first());
            }, [this, groupOf](const CommandContext& c) { const auto* group = d->model.group(groupOf(c)); return group && !group->folders.isEmpty(); },
            {argFolder});
    add("group.convertToFolder", QCoreApplication::translate("WindowSystem", "Convert to tab folder…"), [this, groupOf](const CommandContext& c) {
        const auto source = groupOf(c);
        if (c.args.contains("targetGroup")) return !convertGroupToFolder(source, c.args.value("targetGroup").toUuid()).isNull();
        CommandChoices choices;
        for (const auto windowId : d->model.windowOrder())
            for (const auto id : d->model.centralGroups(windowId)) if (id != source)
                choices.append({{groupDisplayName(id)}, {{"targetGroup", id}}});
        offerChoices(c, "group.convertToFolder", choices);
        return !choices.isEmpty();
    }, [this, groupOf](const CommandContext& c) {
        for (const auto& group : d->model.groups()) if (group.id != groupOf(c) && group.location != GroupLocation::AutoHide) return true;
        return false;
    }, {{QStringLiteral("targetGroup"), CommandArgument::Type::Id,
         QCoreApplication::translate("WindowSystem", "Target tab group ID; asks when omitted.")}});
}
QString WindowManager::tabFolderDisplayName(FolderId folder) const
{
    const auto* record = d->model.folder(folder);
    if (!record) return {};
    if (!record->name.isEmpty()) return record->name;
    const auto tabs = d->model.folderTabs(folder);
    return QCoreApplication::translate("WindowSystem", "Tab folder: %1 (%n tabs)", nullptr, int(tabs.size()))
        .arg(tabs.isEmpty() ? QString() : d->model.tab(tabs.first())->title);
}
} // namespace window_system
