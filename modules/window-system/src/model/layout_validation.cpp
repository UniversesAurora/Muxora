#include "layout_model_p.hpp"

#include <QCoreApplication>
#include <QSet>

#include <cmath>

namespace window_system {

OperationResult LayoutModel::validate() const
{
    if (orderCounter_ > maximumTabOrder) return failure(QCoreApplication::translate("WindowSystem", "The ordering counter exceeds the exact JSON integer range."));
    if (windows_.size() > maximumRecords || groups_.size() > maximumRecords || tabs_.size() > maximumRecords)
        return failure(QCoreApplication::translate("WindowSystem", "The layout exceeds the record limit."));
    if (windowOrder_.size() != windows_.size()) return failure(QCoreApplication::translate("WindowSystem", "Window ordering is incomplete."));
    QSet<QUuid> objectIds;
    QSet<QUuid> orderedWindows;
    QHash<FamilyId, int> roots, members;
    QSet<FamilyId> families;
    for (auto id : windowOrder_) {
        if (!windows_.contains(id) || orderedWindows.contains(id)) return failure(QCoreApplication::translate("WindowSystem", "Window ordering contains invalid references."));
        orderedWindows.insert(id);
    }
    auto registerId = [&](QUuid id) {
        if (id.isNull() || objectIds.contains(id)) return false;
        objectIds.insert(id);
        return true;
    };
    for (auto iterator = windows_.cbegin(); iterator != windows_.cend(); ++iterator) {
        const auto& record = iterator.value();
        if (iterator.key() != record.id || !registerId(record.id) || record.familyId.isNull())
            return failure(QCoreApplication::translate("WindowSystem", "Window identities are invalid."));
        if (record.kind != WindowKind::Workbench && record.kind != WindowKind::Floating)
            return failure(QCoreApplication::translate("WindowSystem", "A window kind is invalid."));
        families.insert(record.familyId);
        ++members[record.familyId];
        if (record.kind == WindowKind::Workbench) ++roots[record.familyId];
        if (!record.activeGroup.isNull() && (!groups_.contains(record.activeGroup)
            || groups_[record.activeGroup].windowId != record.id)) return failure(QCoreApplication::translate("WindowSystem", "The active group is not in its window."));
    }
    for (auto family : families)
        if (roots.value(family) != 1 && members.value(family) != 1) return failure(QCoreApplication::translate("WindowSystem", "Each window family must have exactly one workbench root."));
    for (auto iterator = groups_.cbegin(); iterator != groups_.cend(); ++iterator) {
        const auto& record = iterator.value();
        if (iterator.key() != record.id || !registerId(record.id) || !windows_.contains(record.windowId))
            return failure(QCoreApplication::translate("WindowSystem", "Group identities or window references are invalid."));
        if ((record.edge != Edge::Left && record.edge != Edge::Right && record.edge != Edge::Top && record.edge != Edge::Bottom)
            || (record.location != GroupLocation::Central && record.location != GroupLocation::Pinned
                && record.location != GroupLocation::AutoHide)) return failure(QCoreApplication::translate("WindowSystem", "A group placement is invalid."));
        if (record.tabs.isEmpty() || !record.tabs.contains(record.activeTab))
            return failure(QCoreApplication::translate("WindowSystem", "Groups must contain tabs and a valid active tab."));
        if (record.stickyTabs < 0 || record.stickyTabs > record.tabs.size()
            || (record.location == GroupLocation::AutoHide && record.stickyTabs))
            return failure(QCoreApplication::translate("WindowSystem", "A group's sticky tab count is invalid."));
        if (record.edgeExtent < 32 || record.edgeExtent > 32768) return failure(QCoreApplication::translate("WindowSystem", "An edge extent is invalid."));
        // Tab folders: known to the group, adjacent, outside the sticky run,
        // never empty and never among put-away panels.
        QSet<FolderId> folders, used, finished;
        for (const auto& folder : record.folders) {
            if (!registerId(folder.id) || folder.name.size() > 256 || folder.colorId.size() > 128 || folder.icon.size() > 64 || record.location == GroupLocation::AutoHide)
                return failure(QCoreApplication::translate("WindowSystem", "A tab folder is invalid."));
            folders.insert(folder.id);
        }
        FolderId previous;
        for (int index = 0; index < record.tabs.size(); ++index) {
            const auto folder = folderOfTab(record.tabs.at(index));
            if (folder != previous && !previous.isNull()) finished.insert(previous);
            if (!folder.isNull() && (!folders.contains(folder) || finished.contains(folder) || index < record.stickyTabs))
                return failure(QCoreApplication::translate("WindowSystem", "A tab folder's tabs must be adjacent tabs of its group."));
            if (!folder.isNull()) used.insert(folder);
            previous = folder;
        }
        if (used.size() != folders.size()) return failure(QCoreApplication::translate("WindowSystem", "A tab folder has no tabs."));
    }
    for (auto iterator = tabs_.cbegin(); iterator != tabs_.cend(); ++iterator) {
        if (iterator.key() != iterator->id || !registerId(iterator->id)) return failure(QCoreApplication::translate("WindowSystem", "Tab identities are invalid."));
        if (iterator->colorId.size() > 128 || iterator->openedOrder > orderCounter_ || iterator->visitedOrder > orderCounter_)
            return failure(QCoreApplication::translate("WindowSystem", "Tab appearance or ordering metadata is invalid."));
        if ((iterator->verticalPeekSize && !validPeekPolicy(*iterator->verticalPeekSize))
            || (iterator->horizontalPeekSize && !validPeekPolicy(*iterator->horizontalPeekSize)))
            return failure(QCoreApplication::translate("WindowSystem", "A directional peek size is outside the supported dimensions."));
        if (const auto& saved = iterator->pinnedPosition) {
            if (saved->window.isNull() || saved->group.isNull() || saved->groupIndex < 0
                || saved->groupIndex > maximumRecords || saved->tabIndex < 0 || saved->tabIndex > maximumRecords
                || saved->extent < 32 || saved->extent > 32768
                || (saved->edge != Edge::Left && saved->edge != Edge::Right
                    && saved->edge != Edge::Top && saved->edge != Edge::Bottom))
                return failure(QCoreApplication::translate("WindowSystem", "A pinned position is malformed."));
        }
    }

    // A removed pinned group can return under its original identity. Reserve
    // that identity while its position is dormant, so a loaded tree or pane
    // cannot occupy it and make a later, otherwise valid pin operation fail.
    QSet<GroupId> dormantGroupIds;
    for (const auto& record : tabs_) if (record.pinnedPosition && !groups_.contains(record.pinnedPosition->group)) {
        const auto id = record.pinnedPosition->group;
        if (objectIds.contains(id)) return failure(QCoreApplication::translate("WindowSystem", "A dormant pinned group identity collides with another object."));
        dormantGroupIds.insert(id);
    }

    QSet<QUuid> treeIds;
    QSet<GroupId> placedGroups;
    QSet<TabId> placedTabs;
    QSet<PaneId> placedPanes;
    int nodeCount = 0;
    std::function<OperationResult(LayoutTree, int, const std::function<OperationResult(QUuid)>&)> walk;
    walk = [&](const LayoutTree& tree, int depth, const auto& visit) -> OperationResult {
        if (!tree) return success();
        if (depth > maximumTreeDepth || ++nodeCount > maximumRecords || tree->id.isNull()
            || treeIds.contains(tree->id) || objectIds.contains(tree->id) || dormantGroupIds.contains(tree->id))
            return failure(QCoreApplication::translate("WindowSystem", "Tree nodes are duplicated, invalid or exceed the resource limit."));
        treeIds.insert(tree->id);
        if (tree->isLeaf()) {
            if (tree->itemId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "A tree leaf has no item."));
            return visit(tree->itemId);
        }
        if (!tree->itemId.isNull() || !tree->first || !tree->second
            || (tree->orientation != Qt::Horizontal && tree->orientation != Qt::Vertical)
            || !std::isfinite(tree->ratio) || tree->ratio < 0.05 || tree->ratio > 0.95)
            return failure(QCoreApplication::translate("WindowSystem", "A split node is malformed."));
        auto result = walk(tree->first, depth + 1, visit);
        return result ? walk(tree->second, depth + 1, visit) : result;
    };
    for (const auto& windowRecord : windows_) {
        auto result = walk(windowRecord.central, 0, [&](QUuid groupId) {
            const auto* record = group(groupId);
            if (!record || record->windowId != windowRecord.id || record->location != GroupLocation::Central
                || placedGroups.contains(groupId)) return failure(QCoreApplication::translate("WindowSystem", "Central groups have invalid or duplicate placement."));
            placedGroups.insert(groupId);
            return success();
        });
        if (!result) return result;
        for (auto groupId : windowRecord.edgeGroups) {
            const auto* record = group(groupId);
            if (!record || record->windowId != windowRecord.id || record->location == GroupLocation::Central
                || placedGroups.contains(groupId)) return failure(QCoreApplication::translate("WindowSystem", "Edge groups have invalid or duplicate placement."));
            placedGroups.insert(groupId);
        }
        QSet<GroupId> pinnedGroups;
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
            result = walk(windowRecord.pinnedLayouts[size_t(edge)], 0, [&](QUuid groupId) {
                const auto* record = group(groupId);
                if (!record || record->windowId != windowRecord.id || record->edge != edge
                    || record->location != GroupLocation::Pinned || pinnedGroups.contains(groupId)
                    || !windowRecord.edgeGroups.contains(groupId))
                    return failure(QCoreApplication::translate("WindowSystem", "Pinned trees have invalid or duplicate group placement."));
                pinnedGroups.insert(groupId);
                return success();
            });
            if (!result) return result;
        }
        for (const auto groupId : windowRecord.edgeGroups)
            if (group(groupId)->location == GroupLocation::Pinned && !pinnedGroups.contains(groupId))
                return failure(QCoreApplication::translate("WindowSystem", "A pinned group is missing from its side's layout tree."));
        QSet<GroupId> dormantSlots;
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
            const auto remembered = windowRecord.pinnedRestoreLayouts[size_t(edge)];
            if (!remembered) continue;
            QSet<GroupId> hiddenReferences;
            for (const auto groupId : windowRecord.edgeGroups) {
                const auto* current = group(groupId);
                if (current->edge != edge || current->location != GroupLocation::AutoHide) continue;
                for (const auto tabId : current->tabs) {
                    const auto* currentTab = tab(tabId);
                    if (!currentTab) return failure(QCoreApplication::translate("WindowSystem", "A dormant pinned layout references an unknown tab."));
                    const auto& saved = currentTab->pinnedPosition;
                    if (saved && saved->window == windowRecord.id && saved->edge == edge) {
                        const auto* previous = group(saved->group);
                        if (!previous || (previous->windowId == windowRecord.id && previous->edge == edge
                            && previous->location != GroupLocation::Central)) hiddenReferences.insert(saved->group);
                    }
                }
            }
            bool restorable = false;
            result = walk(remembered, 0, [&](QUuid groupId) {
                const auto* current = group(groupId);
                const bool liveAnchor = current && current->windowId == windowRecord.id && current->edge == edge
                    && current->location == GroupLocation::Pinned;
                if ((!liveAnchor && !hiddenReferences.contains(groupId)) || dormantSlots.contains(groupId))
                    return failure(QCoreApplication::translate("WindowSystem", "Dormant pinned layouts contain invalid or duplicate group slots."));
                dormantSlots.insert(groupId);
                restorable |= hiddenReferences.contains(groupId);
                return success();
            });
            if (!result) return result;
            if (!restorable) return failure(QCoreApplication::translate("WindowSystem", "A dormant pinned layout has no restorable slot."));
        }
        if ((!windowRecord.central && windowRecord.edgeGroups.isEmpty()) != windowRecord.activeGroup.isNull())
            return failure(QCoreApplication::translate("WindowSystem", "A window's active group does not match its contents."));
    }
    if (placedGroups.size() != groups_.size()) return failure(QCoreApplication::translate("WindowSystem", "The layout contains orphan groups."));
    for (const auto& record : groups_)
        for (auto tabId : record.tabs) {
            if (!tabs_.contains(tabId) || placedTabs.contains(tabId)) return failure(QCoreApplication::translate("WindowSystem", "Tabs have invalid or duplicate placement."));
            placedTabs.insert(tabId);
        }
    if (placedTabs.size() != tabs_.size()) return failure(QCoreApplication::translate("WindowSystem", "The layout contains orphan tabs."));
    for (const auto& record : tabs_) {
        if (!record.panes) return failure(QCoreApplication::translate("WindowSystem", "A tab must contain at least one pane."));
        QSet<PaneId> localPanes;
        auto result = walk(record.panes, 0, [&](QUuid paneId) {
            if (objectIds.contains(paneId) || treeIds.contains(paneId) || placedPanes.contains(paneId)
                || dormantGroupIds.contains(paneId))
                return failure(QCoreApplication::translate("WindowSystem", "Pane identities are duplicated or invalid."));
            placedPanes.insert(paneId);
            localPanes.insert(paneId);
            return success();
        });
        if (!result) return result;
        if (!localPanes.contains(record.activePane)) return failure(QCoreApplication::translate("WindowSystem", "A tab's active pane is invalid."));
    }
    for (auto id : treeIds)
        if (placedPanes.contains(id)) return failure(QCoreApplication::translate("WindowSystem", "A pane identity collides with a tree node."));
    if (indexValid_) {
        // A mutation path that skipped rebuildIndex() leaves stale lookups.
        QHash<TabId, GroupId> tabGroup;
        QHash<PaneId, TabId> paneTab;
        QHash<QUuid, NodeOwner> nodeOwner;
        scanIndex(tabGroup, paneTab, nodeOwner);
        if (tabGroup != tabGroup_ || paneTab != paneTab_ || nodeOwner != nodeOwner_)
            return failure(QCoreApplication::translate("WindowSystem", "The lookup index is stale."));
    }
    return success();
}

} // namespace window_system
