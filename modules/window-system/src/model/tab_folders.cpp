#include "layout_model_p.hpp"

#include <QCoreApplication>
#include <QPair>
#include <QSet>

#include <algorithm>

namespace window_system {

FolderId LayoutModel::folderOfTab(TabId id) const
{
    const auto found = tabs_.constFind(id);
    return found == tabs_.cend() ? FolderId{} : found->folder;
}
void LayoutModel::normalizeFoldersUnchecked()
{
    for (auto& group : groups_) {
        QSet<FolderId> known;
        for (const auto& record : group.folders) known.insert(record.id);
        // Put-away panels and sticky tabs hold no folders. A folder split into
        // runs keeps its longest (the first among equals); the others leave it.
        for (int index = 0; index < group.tabs.size(); ++index) {
            auto& tab = tabs_[group.tabs.at(index)];
            if (group.location == GroupLocation::AutoHide || index < group.stickyTabs || !known.contains(tab.folder)) tab.folder = FolderId();
        }
        QHash<FolderId, QPair<int, int>> kept; // start, length
        for (int index = 0; index < group.tabs.size();) {
            const auto id = folderOfTab(group.tabs.at(index));
            int end = index + 1;
            while (end < group.tabs.size() && folderOfTab(group.tabs.at(end)) == id) ++end;
            if (!id.isNull() && (!kept.contains(id) || kept.value(id).second < end - index)) kept.insert(id, {index, end - index});
            index = end;
        }
        QSet<FolderId> seen;
        for (int index = 0; index < group.tabs.size(); ++index) {
            auto& tab = tabs_[group.tabs.at(index)];
            if (tab.folder.isNull()) continue;
            const auto run = kept.value(tab.folder);
            if (index < run.first || index >= run.first + run.second) tab.folder = FolderId();
            else seen.insert(tab.folder);
        }
        group.folders.erase(std::remove_if(group.folders.begin(), group.folders.end(),
            [&](const TabFolderRecord& record) { return !seen.contains(record.id); }), group.folders.end());
    }
}
void LayoutModel::carryFoldersUnchecked(const QHash<TabId, FolderId>& folders, const QVector<TabFolderRecord>& records, GroupId target)
{
    auto& group = groups_[target];
    if (group.location == GroupLocation::AutoHide) return;
    for (auto it = folders.cbegin(); it != folders.cend(); ++it) if (tabs_.contains(it.key())) tabs_[it.key()].folder = it.value();
    for (const auto& record : records) {
        if (std::any_of(group.folders.cbegin(), group.folders.cend(), [&](const TabFolderRecord& r) { return r.id == record.id; })) continue;
        // The records leave where they were, so an identity is never shared.
        for (auto& other : groups_) other.folders.erase(std::remove_if(other.folders.begin(), other.folders.end(),
            [&](const TabFolderRecord& r) { return r.id == record.id; }), other.folders.end());
        group.folders.append(record);
    }
}
const TabFolderRecord* LayoutModel::folder(FolderId folderId) const
{
    for (const auto& group : groups_) for (const auto& record : group.folders) if (record.id == folderId) return &record;
    return nullptr;
}
GroupId LayoutModel::groupForFolder(FolderId folderId) const
{
    for (const auto& group : groups_) for (const auto& record : group.folders) if (record.id == folderId) return group.id;
    return {};
}
QVector<TabId> LayoutModel::folderTabs(FolderId folderId) const
{
    QVector<TabId> result;
    const auto* group = this->group(groupForFolder(folderId));
    if (!group) return result;
    for (const auto id : group->tabs) if (folderOfTab(id) == folderId) result.append(id);
    return result;
}
OperationResult LayoutModel::createFolder(QVector<TabId> tabs, FolderId folderId, QString name, QString colorId)
{
    if (tabs.isEmpty() || folderId.isNull() || folder(folderId))
        return failure(QCoreApplication::translate("WindowSystem", "A tab folder needs new identity and at least one tab."));
    const auto groupId = groupForTab(tabs.first());
    return transact([&](LayoutModel& model) {
        auto& group = model.groups_[groupId];
        if (group.location == GroupLocation::AutoHide)
            return failure(QCoreApplication::translate("WindowSystem", "Put-away panels hold no tab folders."));
        // In strip order, gathered after the first one's place.
        std::sort(tabs.begin(), tabs.end(), [&](TabId a, TabId b) { return group.tabs.indexOf(a) < group.tabs.indexOf(b); });
        for (const auto tab : tabs) if (model.groupForTab(tab) != groupId || group.tabs.indexOf(tab) < group.stickyTabs)
            return failure(QCoreApplication::translate("WindowSystem", "A tab folder's tabs must be tabs of one tab group that are not sticky."));
        if (QSet<TabId>(tabs.cbegin(), tabs.cend()).size() != tabs.size())
            return failure(QCoreApplication::translate("WindowSystem", "A tab folder lists each tab once."));
        int position = int(group.tabs.indexOf(tabs.first()));
        for (const auto tab : tabs) {
            const int index = int(group.tabs.indexOf(tab));
            group.tabs.removeAt(index);
            if (index < position) --position;
        }
        position = std::clamp(position, int(group.stickyTabs), int(group.tabs.size()));
        for (int index = 0; index < tabs.size(); ++index) {
            group.tabs.insert(position + index, tabs.at(index));
            model.tabs_[tabs.at(index)].folder = folderId;
        }
        group.folders.append({folderId, name.trimmed().left(256), colorId, {}, false});
        return success();
    });
}
OperationResult LayoutModel::addTabToFolder(TabId tabId, FolderId folderId)
{
    const auto groupId = groupForFolder(folderId);
    if (groupId.isNull() || groupForTab(tabId) != groupId || isTabSticky(tabId))
        return failure(QCoreApplication::translate("WindowSystem", "The tab and the tab folder must share one tab group, and the tab must not be sticky."));
    return transact([&](LayoutModel& model) {
        auto& group = model.groups_[groupId];
        group.tabs.removeAll(tabId);
        int end = -1;
        for (int index = 0; index < group.tabs.size(); ++index) if (model.tabs_[group.tabs.at(index)].folder == folderId) end = index;
        group.tabs.insert(end + 1, tabId);
        model.tabs_[tabId].folder = folderId;
        return success();
    });
}
OperationResult LayoutModel::removeTabFromFolder(TabId tabId)
{
    const auto* record = tab(tabId);
    if (!record || record->folder.isNull()) return success();
    const auto folderId = record->folder;
    return transact([&](LayoutModel& model) {
        auto& group = model.groups_[model.groupForTab(tabId)];
        // It leaves to just after the folder.
        group.tabs.removeAll(tabId);
        int end = -1;
        for (int index = 0; index < group.tabs.size(); ++index) if (model.tabs_[group.tabs.at(index)].folder == folderId) end = index;
        group.tabs.insert(end < 0 ? group.tabs.size() : end + 1, tabId);
        model.tabs_[tabId].folder = FolderId();
        return success();
    });
}
OperationResult LayoutModel::updateFolder(const TabFolderRecord& changed)
{
    const auto groupId = groupForFolder(changed.id);
    if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab folder."));
    if (changed.name.size() > 256) return failure(QCoreApplication::translate("WindowSystem", "A tab folder name has at most 256 characters."));
    if (*folder(changed.id) == changed) return success();
    return transact([&](LayoutModel& model) {
        for (auto& record : model.groups_[groupId].folders) if (record.id == changed.id) record = changed;
        return success();
    });
}
OperationResult LayoutModel::ungroupFolder(FolderId folderId)
{
    const auto groupId = groupForFolder(folderId);
    if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab folder."));
    return transact([&](LayoutModel& model) {
        for (const auto id : model.groups_[groupId].tabs) if (model.tabs_[id].folder == folderId) model.tabs_[id].folder = FolderId();
        return success();
    });
}
OperationResult LayoutModel::moveFolderWithinGroup(FolderId folderId, int steps)
{
    const auto groupId = groupForFolder(folderId);
    if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab folder."));
    return transact([&](LayoutModel& model) {
        auto& group = model.groups_[groupId];
        // The strip's items after the sticky tabs: single tabs and folders.
        QVector<QVector<TabId>> items;
        for (int index = group.stickyTabs; index < group.tabs.size(); ++index) {
            const auto id = group.tabs.at(index);
            const auto in = model.tabs_[id].folder;
            if (!in.isNull() && !items.isEmpty() && model.tabs_[items.last().first()].folder == in) items.last().append(id);
            else items.append({id});
        }
        int at = -1;
        for (int index = 0; index < items.size(); ++index) if (model.tabs_[items.at(index).first()].folder == folderId) at = index;
        if (at < 0 || items.size() < 2) return success();
        const int count = int(items.size());
        const int target = ((at + steps) % count + count) % count;
        const auto moving = items.takeAt(at);
        items.insert(target, moving);
        QVector<TabId> ordered = group.tabs.mid(0, group.stickyTabs);
        for (const auto& item : items) ordered += item;
        group.tabs = ordered;
        return success();
    });
}
OperationResult LayoutModel::moveFolderToGroup(FolderId folderId, GroupId targetGroup, int index)
{
    const auto sourceId = groupForFolder(folderId);
    const auto* target = group(targetGroup);
    if (sourceId.isNull() || !target) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab folder or target group."));
    if (target->location == GroupLocation::AutoHide)
        return failure(QCoreApplication::translate("WindowSystem", "Put-away panels hold no tab folders."));
    const auto tabs = folderTabs(folderId);
    const auto record = *folder(folderId);
    return transact([&](LayoutModel& model) {
        if (sourceId == targetGroup) {
            // In its own group the index addresses the strip's other tabs.
            auto& group = model.groups_[sourceId];
            for (const auto tab : tabs) group.tabs.removeAll(tab);
            int at = index < 0 ? int(group.tabs.size()) : std::clamp(index, int(group.stickyTabs), int(group.tabs.size()));
            for (const auto tab : tabs) group.tabs.insert(at++, tab);
            group.activeTab = tabs.contains(group.activeTab) ? group.activeTab : tabs.first();
            return success();
        }
        int at = index < 0 ? -1 : std::max<int>(index, model.groups_[targetGroup].stickyTabs);
        for (const auto tab : tabs) {
            auto moved = model.moveTabUnchecked(tab, targetGroup, Placement::Center, at, false);
            if (!moved) return moved;
            model.tabs_[tab].folder = folderId;
            if (at >= 0) at = int(model.groups_[targetGroup].tabs.indexOf(tab)) + 1;
        }
        // The record leaves its old group, if that still exists.
        if (auto source = model.groups_.find(sourceId); source != model.groups_.end())
            source->folders.erase(std::remove_if(source->folders.begin(), source->folders.end(),
                [&](const TabFolderRecord& r) { return r.id == folderId; }), source->folders.end());
        model.groups_[targetGroup].folders.append(record);
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::mergeFolder(FolderId source, FolderId target)
{
    if (source == target || groupForFolder(source).isNull() || groupForFolder(target).isNull())
        return failure(QCoreApplication::translate("WindowSystem", "Unknown tab folder."));
    const auto targetGroup = groupForFolder(target);
    const auto tabs = folderTabs(source);
    return transact([&](LayoutModel& model) {
        for (const auto tab : tabs) {
            if (model.groupForTab(tab) != targetGroup) {
                auto moved = model.moveTabUnchecked(tab, targetGroup, Placement::Center, -1, false);
                if (!moved) return moved;
            }
            auto& group = model.groups_[targetGroup];
            group.tabs.removeAll(tab);
            int end = -1;
            for (int index = 0; index < group.tabs.size(); ++index) if (model.tabs_[group.tabs.at(index)].folder == target) end = index;
            group.tabs.insert(end + 1, tab);
            model.tabs_[tab].folder = target;
        }
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
WindowId LayoutModel::detachFolder(FolderId folderId, WindowKind kind)
{
    WindowId created;
    const auto sourceId = groupForFolder(folderId);
    if (sourceId.isNull()) return {};
    const auto tabs = folderTabs(folderId);
    const auto record = *folder(folderId);
    const auto result = transact([&](LayoutModel& model) {
        created = model.createDetachedUnchecked(kind, model.groups_[sourceId].windowId);
        const auto target = model.createGroupUnchecked(created);
        QHash<TabId, FolderId> folders;
        for (const auto tab : tabs) {
            auto moved = model.moveTabUnchecked(tab, target, Placement::Center, -1);
            if (!moved) return moved;
            folders.insert(tab, folderId);
        }
        model.carryFoldersUnchecked(folders, {record}, target);
        model.eraseEmptyFloatingWindows();
        return success();
    });
    return result ? created : WindowId{};
}
GroupId LayoutModel::convertFolderToGroup(FolderId folderId, Placement placement)
{
    GroupId created;
    const auto sourceId = groupForFolder(folderId);
    if (sourceId.isNull() || placement < Placement::Left || placement > Placement::Bottom) return {};
    const auto tabs = folderTabs(folderId);
    const auto result = transact([&](LayoutModel& model) {
        auto moved = model.moveTabUnchecked(tabs.first(), sourceId, placement, -1, false, FolderId{});
        if (!moved) return moved;
        created = model.groupForTab(tabs.first());
        for (int index = 1; index < tabs.size(); ++index) {
            moved = model.moveTabUnchecked(tabs.at(index), created, Placement::Center, -1, false, FolderId{});
            if (!moved) return moved;
        }
        model.groups_[created].activeTab = tabs.first();
        return success();
    });
    return result ? created : GroupId{};
}
OperationResult LayoutModel::convertGroupToFolder(GroupId sourceId, GroupId targetId, FolderId folderId)
{
    const auto* source = group(sourceId);
    const auto* target = group(targetId);
    if (!source || !target || sourceId == targetId || folderId.isNull() || folder(folderId))
        return failure(QCoreApplication::translate("WindowSystem", "A tab group becomes a tab folder of another tab group."));
    if (target->location == GroupLocation::AutoHide)
        return failure(QCoreApplication::translate("WindowSystem", "Put-away panels hold no tab folders."));
    const auto tabs = source->tabs;
    const auto name = source->name;
    return transact([&](LayoutModel& model) {
        QHash<TabId, FolderId> folders;
        for (const auto tab : tabs) {
            auto moved = model.moveTabUnchecked(tab, targetId, Placement::Center, -1, false);
            if (!moved) return moved;
            folders.insert(tab, folderId);
        }
        // A named group's name becomes the folder's.
        model.carryFoldersUnchecked(folders, {{folderId, name, {}, {}, false}}, targetId);
        model.eraseEmptyFloatingWindows();
        return success();
    });
}

} // namespace window_system
